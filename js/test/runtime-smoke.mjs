// Runtime-neutral smoke test: only web-standard globals (fetch, Response, URL, AbortController).
import { ZerexaPartnerClient, ZerexaApiError, ZerexaNetworkError, ZEREXA_DNS_NAMESERVERS }
  from '../src/index.js';

const seen = [];
const queue = [
  new Response(JSON.stringify({ success: true, fqdn: 'hello.fj.kg' }), { status: 200 }),
  new Response(JSON.stringify({ success: false, code: 'EMAIL_MISMATCH', error: 'mismatch' }), { status: 403 }),
  new Response(JSON.stringify({ success: false, code: 'DOMAIN_BUSY', error: 'busy', retryAfterSeconds: 0 }), { status: 409 }),
  new Response(JSON.stringify({ success: true, alreadyRegistered: true }), { status: 200 })
];
const fetch = async (url, init) => { seen.push([init.method, new URL(url).pathname]); return queue.shift(); };
const client = new ZerexaPartnerClient({ partnerId: 'acme', token: 't', fetch });
const reg = { email: 'u@example.com', subdomain: 'hello', domain: 'fj.kg', nameservers: [...ZEREXA_DNS_NAMESERVERS] };

const ok = await client.domains.register(reg);
if (ok.fqdn !== 'hello.fj.kg') throw new Error('register result');
try { await client.domains.get({ email: 'u@example.com', fqdn: 'x.fj.kg' }); throw new Error('no error'); }
catch (e) { if (!(e instanceof ZerexaApiError) || e.code !== 'EMAIL_MISMATCH' || e.status !== 403) throw e; }
const retried = await client.domains.register(reg);
if (!retried.alreadyRegistered || seen.length !== 4) throw new Error('busy retry');

const stall = new ZerexaPartnerClient({ partnerId: 'acme', token: 't', timeoutMs: 20, maxRetries: 0,
  fetch: (u, init) => new Promise((_, rej) => init.signal.addEventListener('abort', () => rej(new Error('aborted')))) });
try { await stall.domains.list({ email: 'u@example.com' }); throw new Error('no timeout'); }
catch (e) { if (!(e instanceof ZerexaNetworkError) || !e.timeout) throw e; }

console.log('OK', JSON.stringify(seen));
