use crate::error::{invalid, ApiError, Error, NetworkError};
use crate::resources::{Dns, Domains, HostedZones};
use crate::Result;
use serde_json::{Map, Value};
use std::fmt;
use std::io::Read;
use std::sync::Arc;
use std::time::Duration;

/// The SDK version.
pub const VERSION: &str = env!("CARGO_PKG_VERSION");
/// The production API address.
pub const DEFAULT_BASE_URL: &str = "https://nic.fj.kg";
/// Nameservers that host a domain on Zerexa DNS.
pub const ZEREXA_DNS_NAMESERVERS: [&str; 4] = [
    "ns1.dns.zerexa.net",
    "ns2.dns.zerexa.net",
    "ns3.dns.zerexa.net",
    "ns4.dns.zerexa.net",
];

const MAX_RETRY_DELAY: f64 = 30.0;
const MAX_RESPONSE_BYTES: u64 = 8 << 20;

/// HTTP method for [`Client::request`].
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Method {
    Get,
    Post,
}

type SleepFn = Arc<dyn Fn(Duration) + Send + Sync>;

/// Builds a [`Client`].
pub struct ClientBuilder {
    partner_id: String,
    token: String,
    base_url: String,
    timeout: Duration,
    max_retries: u32,
    user_agent: Option<String>,
    env_proxy: bool,
    sleep: SleepFn,
}

impl ClientBuilder {
    /// API address; defaults to [`DEFAULT_BASE_URL`]. It may carry a path prefix.
    pub fn base_url(mut self, url: impl Into<String>) -> Self {
        self.base_url = url.into();
        self
    }
    /// Per-attempt timeout; default 15 seconds.
    pub fn timeout(mut self, timeout: Duration) -> Self {
        self.timeout = timeout;
        self
    }
    /// Retry limit; default 2. Zero disables retries.
    pub fn max_retries(mut self, n: u32) -> Self {
        self.max_retries = n;
        self
    }
    /// Text appended to the SDK's User-Agent.
    pub fn user_agent(mut self, ua: impl Into<String>) -> Self {
        self.user_agent = Some(ua.into());
        self
    }
    /// Use the `HTTPS_PROXY` / `ALL_PROXY` environment variables (default true).
    pub fn env_proxy(mut self, enabled: bool) -> Self {
        self.env_proxy = enabled;
        self
    }
    #[cfg(test)]
    pub(crate) fn sleep_fn(mut self, f: impl Fn(Duration) + Send + Sync + 'static) -> Self {
        self.sleep = Arc::new(f);
        self
    }

    /// Validates the settings and returns the client.
    pub fn build(self) -> Result<Client> {
        let id = &self.partner_id;
        let id_ok = !id.is_empty()
            && id.len() <= 32
            && id
                .bytes()
                .all(|b| b.is_ascii_lowercase() || b.is_ascii_digit() || b == b'-')
            && !id.starts_with('-');
        if !id_ok {
            return Err(invalid("partner_id must be 1-32 lowercase letters, digits or hyphens, starting with a letter or digit"));
        }
        let token = self.token.trim().to_string();
        if token.is_empty() {
            return Err(invalid("token is required"));
        }
        let base = self.base_url.trim_end_matches('/').to_string();
        let host = base
            .strip_prefix("https://")
            .or_else(|| base.strip_prefix("http://"));
        if host.is_none_or(|h| h.is_empty() || h.starts_with('/')) {
            return Err(invalid("base_url must be an absolute https URL"));
        }
        if self.timeout.is_zero() {
            return Err(invalid("timeout must be positive"));
        }
        let mut config = ureq::Agent::config_builder()
            .timeout_global(Some(self.timeout))
            .max_redirects(0) // never resend the token to another host
            .http_status_as_error(false);
        if !self.env_proxy {
            config = config.proxy(None);
        }
        let user_agent = match &self.user_agent {
            Some(extra) => format!("zerexa-partner-sdk-rust/{VERSION} {extra}"),
            None => format!("zerexa-partner-sdk-rust/{VERSION}"),
        };
        Ok(Client {
            inner: Arc::new(Inner {
                partner_id: self.partner_id,
                base_url: base,
                token,
                timeout: self.timeout,
                max_retries: self.max_retries,
                user_agent,
                agent: config.build().into(),
                sleep: self.sleep,
            }),
        })
    }
}

struct Inner {
    partner_id: String,
    base_url: String,
    token: String,
    timeout: Duration,
    max_retries: u32,
    user_agent: String,
    agent: ureq::Agent,
    sleep: SleepFn,
}

/// Client for one partner. Cheap to clone and safe to share between threads.
#[derive(Clone)]
pub struct Client {
    inner: Arc<Inner>,
}

impl fmt::Debug for Client {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        // The token is deliberately left out.
        f.debug_struct("Client")
            .field("partner_id", &self.inner.partner_id)
            .field("base_url", &self.inner.base_url)
            .finish()
    }
}

impl Client {
    /// Starts building a client for `partner_id` with its inbound token.
    pub fn builder(partner_id: impl Into<String>, token: impl Into<String>) -> ClientBuilder {
        ClientBuilder {
            partner_id: partner_id.into(),
            token: token.into(),
            base_url: DEFAULT_BASE_URL.to_string(),
            timeout: Duration::from_secs(15),
            max_retries: 2,
            user_agent: None,
            env_proxy: true,
            sleep: Arc::new(std::thread::sleep),
        }
    }

    /// The partner ID this client calls as.
    pub fn partner_id(&self) -> &str {
        &self.inner.partner_id
    }

    /// Domains registered through this partner.
    pub fn domains(&self) -> Domains<'_> {
        Domains { c: self }
    }
    /// Records of a domain on Zerexa DNS, or of a hosted zone.
    pub fn dns(&self) -> Dns<'_> {
        Dns { c: self }
    }
    /// Any domain hosted on Zerexa DNS through this partner.
    pub fn hosted_zones(&self) -> HostedZones<'_> {
        HostedZones { c: self }
    }

    /// Quota pre-check. Partner registrations are unlimited except for banned accounts.
    pub fn quota(&self, email: &str, domain: &str) -> Result<Value> {
        let q = [
            ("email", crate::resources::email("email", email)?),
            ("domain", crate::resources::text("domain", domain)?),
        ];
        self.request(Method::Get, "quota", &q, None, true)
    }

    /// Low-level call to `/api/<partner_id>/<path>`. Returns the decoded JSON body.
    pub fn request(
        &self,
        method: Method,
        path: &str,
        query: &[(&str, String)],
        body: Option<&Value>,
        idempotent: bool,
    ) -> Result<Value> {
        let inner = &*self.inner;
        let mut url = format!("{}/api/{}/{}", inner.base_url, inner.partner_id, path);
        if !query.is_empty() {
            let encoded: Vec<String> = query
                .iter()
                .map(|(k, v)| format!("{}={}", encode(k), encode(v)))
                .collect();
            url.push('?');
            url.push_str(&encoded.join("&"));
        }
        let payload = body.map(|b| b.to_string());
        let auth = format!("Bearer {}", inner.token);

        let mut attempt: u32 = 0;
        loop {
            let sent = match (method, &payload) {
                (Method::Get, _) => self.with_headers(inner.agent.get(&url), &auth).call(),
                (Method::Post, Some(p)) => self
                    .with_headers(inner.agent.post(&url), &auth)
                    .header("Content-Type", "application/json")
                    .send(p.as_bytes()),
                (Method::Post, None) => self
                    .with_headers(inner.agent.post(&url), &auth)
                    .send_empty(),
            };
            let mut response = match sent {
                Ok(r) => r,
                Err(err) => {
                    let network = network_error(&err, inner.timeout);
                    if idempotent && attempt < inner.max_retries {
                        (inner.sleep)(backoff(attempt));
                        attempt += 1;
                        continue;
                    }
                    return Err(Error::Network(network));
                }
            };
            let status = response.status().as_u16();
            let retry_header = response
                .headers()
                .get("retry-after")
                .and_then(|v| v.to_str().ok())
                .map(str::to_string);
            let mut raw = String::new();
            if let Err(err) = response
                .body_mut()
                .as_reader()
                .take(MAX_RESPONSE_BYTES)
                .read_to_string(&mut raw)
            {
                let timed_out = err.kind() == std::io::ErrorKind::TimedOut;
                let network = NetworkError {
                    timeout: timed_out,
                    message: err.to_string(),
                };
                if idempotent && attempt < inner.max_retries {
                    (inner.sleep)(backoff(attempt));
                    attempt += 1;
                    continue;
                }
                return Err(Error::Network(network));
            }

            let data: Option<Map<String, Value>> = match serde_json::from_str::<Value>(&raw) {
                Ok(Value::Object(map)) => Some(map),
                _ => None,
            };
            let ok = (200..300).contains(&status);
            if ok {
                if let Some(map) = &data {
                    if map.get("success") != Some(&Value::Bool(false)) {
                        return Ok(Value::Object(map.clone()));
                    }
                }
            }

            let code = data
                .as_ref()
                .and_then(|m| m.get("code"))
                .and_then(Value::as_str)
                .map(str::to_string)
                .or_else(|| ok.then(|| "INVALID_RESPONSE".to_string()));
            let message = data
                .as_ref()
                .and_then(|m| m.get("error"))
                .and_then(Value::as_str)
                .filter(|s| !s.is_empty())
                .map(str::to_string)
                .unwrap_or_else(|| {
                    if ok {
                        "Response was not a JSON success body".into()
                    } else {
                        format!("HTTP {status}")
                    }
                });
            let retry_after = data
                .as_ref()
                .and_then(|m| m.get("retryAfterSeconds"))
                .and_then(Value::as_f64)
                .filter(|v| *v >= 0.0)
                .or_else(|| {
                    retry_header
                        .as_deref()
                        .and_then(|h| h.trim().parse::<f64>().ok())
                        .filter(|v| *v >= 0.0)
                });
            let banned = data.as_ref().and_then(|m| m.get("banned")) == Some(&Value::Bool(true));

            let busy = matches!(code.as_deref(), Some("DOMAIN_BUSY") | Some("ACCOUNT_BUSY"));
            let transient =
                idempotent && (status == 502 || status == 504 || (status == 503 && code.is_none()));
            if (busy || transient) && attempt < inner.max_retries {
                let delay = match retry_after {
                    Some(s) => Duration::from_secs_f64(s.min(MAX_RETRY_DELAY)),
                    None => backoff(attempt),
                };
                (inner.sleep)(delay);
                attempt += 1;
                continue;
            }
            return Err(Error::Api(ApiError {
                status,
                code,
                message,
                retry_after_seconds: retry_after,
                banned,
                body: data.map(Value::Object),
            }));
        }
    }

    fn with_headers<B>(&self, req: ureq::RequestBuilder<B>, auth: &str) -> ureq::RequestBuilder<B> {
        req.header("Accept", "application/json")
            .header("Authorization", auth)
            .header("User-Agent", self.inner.user_agent.as_str())
    }
}

fn backoff(attempt: u32) -> Duration {
    Duration::from_secs_f64((0.5 * 2f64.powi(attempt.min(16) as i32)).min(MAX_RETRY_DELAY))
}

fn network_error(err: &ureq::Error, timeout: Duration) -> NetworkError {
    let timed_out = match err {
        ureq::Error::Timeout(_) => true,
        ureq::Error::Io(io) => io.kind() == std::io::ErrorKind::TimedOut,
        _ => false,
    };
    NetworkError {
        timeout: timed_out,
        message: if timed_out {
            format!("timed out after {timeout:?}")
        } else {
            err.to_string()
        },
    }
}

/// Percent-encodes a query component (RFC 3986 unreserved characters pass through).
fn encode(s: &str) -> String {
    let mut out = String::with_capacity(s.len());
    for b in s.bytes() {
        match b {
            b'A'..=b'Z' | b'a'..=b'z' | b'0'..=b'9' | b'-' | b'_' | b'.' | b'~' => {
                out.push(b as char)
            }
            _ => out.push_str(&format!("%{b:02X}")),
        }
    }
    out
}
