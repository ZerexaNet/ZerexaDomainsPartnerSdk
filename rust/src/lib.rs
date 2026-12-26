//! Client for the Zerexa Domains partner API (`/api/<partner_id>/*`).
//!
//! Keep the inbound token on your server: it can register, transfer and delete domains.
//!
//! ```no_run
//! use zerexa_partner_sdk::{Client, RegisterParams, ZEREXA_DNS_NAMESERVERS};
//!
//! let client = Client::builder("partner2", std::env::var("ZEREXA_PARTNER_TOKEN")?).build()?;
//! let result = client.domains().register(&RegisterParams {
//!     email: "user@example.com",
//!     subdomain: "hello",
//!     domain: "fj.kg",
//!     nameservers: &ZEREXA_DNS_NAMESERVERS,
//!     whois_privacy: Some(true),
//! })?;
//! println!("{}", result["fqdn"]);
//! # Ok::<(), Box<dyn std::error::Error>>(())
//! ```
//!
//! Retries follow `spec/CLIENT_SPEC.md`: busy responses (`DOMAIN_BUSY` / `ACCOUNT_BUSY`)
//! after `retryAfterSeconds`; network errors, timeouts, 502/504 and an uncoded 503 only
//! for GET requests and the idempotent register / hosted-zone create calls.

mod client;
mod error;
mod resources;

pub use client::{
    Client, ClientBuilder, Method, DEFAULT_BASE_URL, VERSION, ZEREXA_DNS_NAMESERVERS,
};
pub use error::{ApiError, Error, NetworkError};
pub use resources::{
    Dns, DnsRecordInput, Domains, HostedZones, RegisterParams, UpdateNameserversParams,
};
pub use serde_json::Value;

/// Result type of every SDK call.
pub type Result<T, E = Error> = std::result::Result<T, E>;

#[cfg(test)]
mod tests;
