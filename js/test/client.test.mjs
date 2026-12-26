import test from 'node:test';
import assert from 'node:assert/strict';
import { createRequire } from 'node:module';
import { inspect } from 'node:util';
import {
  ZerexaPartnerClient, ZerexaApiError, ZerexaNetworkError, ZEREXA_DNS_NAMESERVERS, createPartnerClient, VERSION
} from '../src/index.js';

const TOKEN = 'secret-inbound-token';

function json(status, body, headers = {}) {
  return new Response(JSON.stringify(body), { status, headers: { 'Content-Type': 'application/json', ...headers } });
}

// Records each call and answers from a queue (the last entry repeats).
function recorder(...responses) {
  const calls = [];
  const fetch = async (url, init) => {
    calls.push({ url: new URL(url), init, body: init.body ? JSON.parse(init.body) : undefined });
    const next = responses.length > 1 ? responses.shift() : responses[0];
    if (next instanceof Error) throw next;
    return typeof next === 'function' ? next(url, init) : next.clone();
  };
  return { calls, fetch };
}

function client(fetch, extra = {}) {
  return new ZerexaPartnerClient({ partnerId: 'acme', token: TOKEN, fetch, ...extra });
}

test('every method hits the documented path, method, query and body', async () => {
  const ok = json(200, { success: true });
  const cases = [
    [c => c.quota({ email: 'U@Example.com', domain: 'fj.kg' }), 'GET', '/api/acme/quota', { email: 'u@example.com', domain: 'fj.kg' }, undefined],
    [c => c.domains.register({ email: 'u@example.com', subdomain: 'hello', domain: 'fj.kg', nameservers: [...ZEREXA_DNS_NAMESERVERS], whoisPrivacy: false }),
      'POST', '/api/acme/register', {}, { email: 'u@example.com', subdomain: 'hello', domain: 'fj.kg', nameservers: ['ns1.dns.zerexa.net', 'ns2.dns.zerexa.net', 'ns3.dns.zerexa.net', 'ns4.dns.zerexa.net'], whoisPrivacy: false }],
    [c => c.domains.list({ email: 'u@example.com' }), 'GET', '/api/acme/domains', { email: 'u@example.com' }, undefined],
    [c => c.domains.get({ email: 'u@example.com', fqdn: 'hello.fj.kg' }), 'GET', '/api/acme/domain', { email: 'u@example.com', fqdn: 'hello.fj.kg' }, undefined],
    [c => c.domains.updateNameservers({ email: 'u@example.com', fqdn: 'hello.fj.kg', nameservers: ['a.example.net', 'b.example.net'] }),
      'POST', '/api/acme/update', {}, { email: 'u@example.com', fqdn: 'hello.fj.kg', nameservers: ['a.example.net', 'b.example.net'] }],
    [c => c.domains.setWhoisPrivacy({ email: 'u@example.com', fqdn: 'hello.fj.kg', enabled: false }),
      'POST', '/api/acme/whois-privacy', {}, { email: 'u@example.com', fqdn: 'hello.fj.kg', enabled: false }],
    [c => c.domains.transfer({ email: 'u@example.com', fqdn: 'hello.fj.kg', recipientEmail: 'v@example.com' }),
      'POST', '/api/acme/transfer', {}, { email: 'u@example.com', fqdn: 'hello.fj.kg', recipient_email: 'v@example.com' }],
    [c => c.domains.delete({ email: 'u@example.com', fqdn: 'hello.fj.kg' }), 'POST', '/api/acme/delete', {}, { email: 'u@example.com', fqdn: 'hello.fj.kg' }],
    [c => c.dns.list({ email: 'u@example.com', fqdn: 'hello.fj.kg' }), 'GET', '/api/acme/dns/records', { email: 'u@example.com', fqdn: 'hello.fj.kg' }, undefined],
    [c => c.dns.create({ email: 'u@example.com', fqdn: 'hello.fj.kg', record: { name: 'www.hello.fj.kg', type: 'A', content: '192.0.2.9', ttl: 600 } }),
      'POST', '/api/acme/dns/records', {}, { email: 'u@example.com', fqdn: 'hello.fj.kg', action: 'create', record: { name: 'www.hello.fj.kg', type: 'A', content: '192.0.2.9', ttl: 600 } }],
    [c => c.dns.update({ email: 'u@example.com', fqdn: 'hello.fj.kg', id: 7, record: { name: 'www.hello.fj.kg', type: 'A', content: '192.0.2.10' } }),
      'POST', '/api/acme/dns/records', {}, { email: 'u@example.com', fqdn: 'hello.fj.kg', action: 'update', id: '7', record: { name: 'www.hello.fj.kg', type: 'A', content: '192.0.2.10' } }],
    [c => c.dns.delete({ email: 'u@example.com', fqdn: 'hello.fj.kg', id: '7' }),
      'POST', '/api/acme/dns/records', {}, { email: 'u@example.com', fqdn: 'hello.fj.kg', action: 'delete', id: '7' }],
    [c => c.hostedZones.create({ email: 'u@example.com', domain: 'example.com' }), 'POST', '/api/acme/hosted-zones', {}, { email: 'u@example.com', domain: 'example.com' }],
    [c => c.hostedZones.list({ email: 'u@example.com' }), 'GET', '/api/acme/hosted-zones', { email: 'u@example.com' }, undefined],
    [c => c.hostedZones.get({ email: 'u@example.com', domain: 'example.com' }), 'GET', '/api/acme/hosted-zone', { email: 'u@example.com', domain: 'example.com' }, undefined],
    [c => c.hostedZones.transfer({ email: 'u@example.com', domain: 'example.com', recipientEmail: 'v@example.com' }),
      'POST', '/api/acme/hosted-zones/transfer', {}, { email: 'u@example.com', domain: 'example.com', recipient_email: 'v@example.com' }],
    [c => c.hostedZones.delete({ email: 'u@example.com', domain: 'example.com' }), 'POST', '/api/acme/hosted-zones/delete', {}, { email: 'u@example.com', domain: 'example.com' }]
  ];
  for (const [call, method, pathname, query, body] of cases) {
    const { calls, fetch } = recorder(ok);
    await call(client(fetch));
    assert.equal(calls.length, 1, pathname);
    const [{ url, init, body: sent }] = calls;
    assert.equal(url.origin, 'https://nic.fj.kg');
    assert.equal(init.method, method, pathname);
    assert.equal(url.pathname, pathname);
    assert.deepEqual(Object.fromEntries(url.searchParams), query, `${pathname} query`);
    assert.deepEqual(sent, body, `${pathname} body`);
    assert.equal(init.headers.Authorization, `Bearer ${TOKEN}`);
    assert.equal(init.headers['User-Agent'], `zerexa-partner-sdk/${VERSION}`);
    assert.equal(init.headers['Content-Type'], body === undefined ? undefined : 'application/json');
  }
});

test('query values are URL-encoded', async () => {
  const { calls, fetch } = recorder(json(200, { success: true }));
  await client(fetch).domains.list({ email: 'a+tag@example.com' });
  assert.match(calls[0].url.search, /email=a%2Btag%40example\.com/);
});

test('baseUrl may have a trailing slash and a path prefix', async () => {
  const { calls, fetch } = recorder(json(200, { success: true }));
  await client(fetch, { baseUrl: 'https://staging.example.com/zerexa/' }).domains.list({ email: 'u@example.com' });
  assert.equal(calls[0].url.href, 'https://staging.example.com/zerexa/api/acme/domains?email=u%40example.com');
});

test('HTTP errors become ZerexaApiError with status, code and body', async () => {
  const { fetch } = recorder(json(403, { success: false, code: 'EMAIL_MISMATCH', error: 'Email does not match the domain owner' }));
  await assert.rejects(client(fetch).domains.get({ email: 'u@example.com', fqdn: 'x.fj.kg' }), (error) => {
    assert.ok(error instanceof ZerexaApiError);
    assert.equal(error.status, 403);
    assert.equal(error.code, 'EMAIL_MISMATCH');
    assert.equal(error.message, 'Email does not match the domain owner');
    assert.equal(error.banned, false);
    assert.equal(error.body.code, 'EMAIL_MISMATCH');
    return true;
  });
});

test('banned accounts are flagged on the error', async () => {
  const { fetch } = recorder(json(403, { success: false, banned: true, error: 'Account banned' }));
  await assert.rejects(client(fetch).quota({ email: 'u@example.com', domain: 'fj.kg' }),
    (error) => error instanceof ZerexaApiError && error.banned === true && error.code === null);
});

test('a 200 response with success: false is still an error', async () => {
  const { fetch } = recorder(json(200, { success: false, code: 'SOMETHING', error: 'nope' }));
  await assert.rejects(client(fetch).domains.list({ email: 'u@example.com' }),
    (error) => error instanceof ZerexaApiError && error.status === 200 && error.code === 'SOMETHING');
});

test('a non-JSON error page keeps the HTTP status', async () => {
  const { fetch } = recorder(new Response('<html>Bad gateway</html>', { status: 400 }));
  await assert.rejects(client(fetch).domains.list({ email: 'u@example.com' }),
    (error) => error instanceof ZerexaApiError && error.status === 400 && error.code === null && error.body === null);
});

test('DOMAIN_BUSY is retried after retryAfterSeconds, then succeeds', async () => {
  const { calls, fetch } = recorder(
    json(409, { success: false, code: 'DOMAIN_BUSY', error: 'busy', retryAfterSeconds: 0 }),
    json(200, { success: true, fqdn: 'hello.fj.kg', alreadyRegistered: true })
  );
  const result = await client(fetch).domains.register({
    email: 'u@example.com', subdomain: 'hello', domain: 'fj.kg', nameservers: [...ZEREXA_DNS_NAMESERVERS]
  });
  assert.equal(calls.length, 2);
  assert.equal(result.alreadyRegistered, true);
});

test('busy responses stop after maxRetries and surface retryAfterSeconds', async () => {
  const { calls, fetch } = recorder(json(409, { success: false, code: 'ACCOUNT_BUSY', error: 'busy', retryAfterSeconds: 0 }));
  await assert.rejects(
    client(fetch, { maxRetries: 2 }).domains.register({ email: 'u@example.com', subdomain: 'a', domain: 'fj.kg', nameservers: ['a.example.net', 'b.example.net'] }),
    (error) => error.code === 'ACCOUNT_BUSY' && error.retryAfterSeconds === 0);
  assert.equal(calls.length, 3);
});

test('Retry-After header is used when the body has no retryAfterSeconds', async () => {
  const { fetch } = recorder(json(409, { success: false, code: 'DOMAIN_BUSY', error: 'busy' }, { 'Retry-After': '0' }));
  await assert.rejects(client(fetch, { maxRetries: 0 }).domains.list({ email: 'u@example.com' }),
    (error) => error.retryAfterSeconds === 0);
});

test('network failures are retried for GET and for documented idempotent POSTs', async () => {
  for (const call of [
    (c) => c.domains.list({ email: 'u@example.com' }),
    (c) => c.domains.register({ email: 'u@example.com', subdomain: 'a', domain: 'fj.kg', nameservers: ['a.example.net', 'b.example.net'] }),
    (c) => c.hostedZones.create({ email: 'u@example.com', domain: 'example.com' })
  ]) {
    const { calls, fetch } = recorder(new TypeError('fetch failed'), json(200, { success: true }));
    await call(client(fetch, { maxRetries: 1 }));
    assert.equal(calls.length, 2);
  }
});

test('network failures are never retried for non-idempotent POSTs', async () => {
  for (const call of [
    (c) => c.domains.delete({ email: 'u@example.com', fqdn: 'a.fj.kg' }),
    (c) => c.domains.transfer({ email: 'u@example.com', fqdn: 'a.fj.kg', recipientEmail: 'v@example.com' }),
    (c) => c.dns.create({ email: 'u@example.com', fqdn: 'a.fj.kg', record: { name: 'a.fj.kg', type: 'A', content: '192.0.2.1' } })
  ]) {
    const { calls, fetch } = recorder(new TypeError('fetch failed'), json(200, { success: true }));
    await assert.rejects(call(client(fetch, { maxRetries: 3 })), (error) => {
      assert.ok(error instanceof ZerexaNetworkError);
      assert.equal(error.timeout, false);
      assert.ok(error.cause instanceof TypeError);
      return true;
    });
    assert.equal(calls.length, 1);
  }
});

test('502 is retried for GET; a coded 503 configuration error is not', async () => {
  const flaky = recorder(json(502, { success: false, code: 'DNS_PROVIDER_ERROR', error: 'upstream' }), json(200, { success: true }));
  await client(flaky.fetch, { maxRetries: 1 }).dns.list({ email: 'u@example.com', fqdn: 'a.fj.kg' });
  assert.equal(flaky.calls.length, 2);

  const disabled = recorder(json(503, { success: false, code: 'NOXC_NOT_CONFIGURED', error: 'disabled' }));
  await assert.rejects(client(disabled.fetch, { maxRetries: 3 }).domains.list({ email: 'u@example.com' }),
    (error) => error.code === 'NOXC_NOT_CONFIGURED');
  assert.equal(disabled.calls.length, 1);
});

test('a stalled request times out with ZerexaNetworkError.timeout', async () => {
  const fetch = (url, init) => new Promise((_, reject) => {
    init.signal.addEventListener('abort', () => reject(new DOMException('aborted', 'AbortError')));
  });
  await assert.rejects(client(fetch, { timeoutMs: 20, maxRetries: 0 }).domains.list({ email: 'u@example.com' }),
    (error) => error instanceof ZerexaNetworkError && error.timeout === true);
});

test('a caller abort rejects immediately and is not retried', async () => {
  let calls = 0;
  const fetch = (url, init) => new Promise((_, reject) => {
    calls += 1;
    init.signal.addEventListener('abort', () => reject(new DOMException('aborted', 'AbortError')));
  });
  const controller = new AbortController();
  const pending = client(fetch, { maxRetries: 3 }).domains.list({ email: 'u@example.com' }, { signal: controller.signal });
  controller.abort(new Error('caller stopped'));
  await assert.rejects(pending, /caller stopped/);
  assert.equal(calls, 1);
});

test('invalid arguments throw TypeError before any request', async () => {
  const { calls, fetch } = recorder(json(200, { success: true }));
  const c = client(fetch);
  assert.throws(() => c.domains.list({}), TypeError);
  assert.throws(() => c.domains.list({ email: 'not-an-email' }), TypeError);
  assert.throws(() => c.domains.register({ email: 'u@example.com', subdomain: 'a', domain: 'fj.kg', nameservers: ['only.one'] }), TypeError);
  assert.throws(() => c.domains.setWhoisPrivacy({ email: 'u@example.com', fqdn: 'a.fj.kg' }), TypeError);
  assert.throws(() => c.dns.update({ email: 'u@example.com', fqdn: 'a.fj.kg', record: { name: 'a', type: 'A', content: '1.2.3.4' } }), TypeError);
  assert.throws(() => c.domains.transfer({ email: 'u@example.com', fqdn: 'a.fj.kg' }), TypeError);
  assert.equal(calls.length, 0);
});

test('constructor validates its options', () => {
  const fetch = async () => json(200, { success: true });
  assert.throws(() => new ZerexaPartnerClient({ token: TOKEN, fetch }), /partnerId/);
  assert.throws(() => new ZerexaPartnerClient({ partnerId: 'Bad_ID', token: TOKEN, fetch }), /partnerId/);
  assert.throws(() => new ZerexaPartnerClient({ partnerId: 'acme', fetch }), /token/);
  assert.throws(() => new ZerexaPartnerClient({ partnerId: 'acme', token: TOKEN, baseUrl: 'ftp://x', fetch }), /baseUrl/);
  assert.throws(() => new ZerexaPartnerClient({ partnerId: 'acme', token: TOKEN, maxRetries: -1, fetch }), /maxRetries/);
});

test('the token never appears in JSON or inspect output', () => {
  const c = client(async () => json(200, { success: true }));
  assert.ok(!JSON.stringify(c).includes(TOKEN));
  assert.ok(!inspect(c, { depth: 5, showHidden: true }).includes(TOKEN));
});

test('refuses to run in a browser page unless explicitly allowed', () => {
  globalThis.window = {};
  globalThis.document = {};
  try {
    assert.throws(() => client(async () => json(200, { success: true })), /must run on your server/);
    assert.doesNotThrow(() => client(async () => json(200, { success: true }), { dangerouslyAllowBrowser: true }));
  } finally {
    delete globalThis.window;
    delete globalThis.document;
  }
});

test('the default fetch is called on globalThis (Workers rejects detached fetch)', async () => {
  const original = globalThis.fetch;
  let receiver;
  globalThis.fetch = function (url, init) {
    receiver = this;
    return Promise.resolve(json(200, { success: true }));
  };
  try {
    await new ZerexaPartnerClient({ partnerId: 'acme', token: TOKEN }).domains.list({ email: 'u@example.com' });
    assert.equal(receiver, globalThis);
  } finally {
    globalThis.fetch = original;
  }
});

test('createPartnerClient is equivalent to new ZerexaPartnerClient', () => {
  assert.ok(createPartnerClient({ partnerId: 'acme', token: TOKEN, fetch: async () => {} }) instanceof ZerexaPartnerClient);
});

test('the CommonJS build exposes the same API and works', async () => {
  const require = createRequire(import.meta.url);
  const cjs = require('../dist/index.cjs');
  assert.deepEqual(Object.keys(cjs).sort(),
    ['DEFAULT_BASE_URL', 'VERSION', 'ZEREXA_DNS_NAMESERVERS', 'ZerexaApiError', 'ZerexaNetworkError', 'ZerexaPartnerClient', 'createPartnerClient']);
  const { calls, fetch } = recorder(json(200, { success: true, domains: [] }));
  const result = await new cjs.ZerexaPartnerClient({ partnerId: 'acme', token: TOKEN, fetch }).domains.list({ email: 'u@example.com' });
  assert.deepEqual(result.domains, []);
  assert.equal(calls[0].url.pathname, '/api/acme/domains');
});

test('dist/index.cjs is regenerated from the current source', async () => {
  const { readFileSync } = await import('node:fs');
  const { buildCjs } = await import('../scripts/build-cjs.mjs');
  const source = readFileSync(new URL('../src/index.js', import.meta.url), 'utf8');
  const built = readFileSync(new URL('../dist/index.cjs', import.meta.url), 'utf8');
  assert.equal(built, buildCjs(source), 'dist/index.cjs is stale: run npm run build in packages/partner-sdk');
});
