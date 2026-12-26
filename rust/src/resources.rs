use crate::client::{Client, Method};
use crate::error::invalid;
use crate::Result;
use serde_json::{json, Map, Value};

pub(crate) fn text(name: &str, v: &str) -> Result<String> {
    let v = v.trim();
    if v.is_empty() {
        return Err(invalid(format!("{name} is required")));
    }
    Ok(v.to_string())
}

pub(crate) fn email(name: &str, v: &str) -> Result<String> {
    let v = text(name, v)?.to_lowercase();
    let valid = !v.chars().any(char::is_whitespace)
        && v.matches('@').count() == 1
        && v.split_once('@').is_some_and(|(local, host)| {
            !local.is_empty()
                && host.contains('.')
                && !host.starts_with('.')
                && !host.ends_with('.')
        });
    if !valid {
        return Err(invalid(format!("{name} is not a valid email address")));
    }
    Ok(v)
}

fn nameservers(list: &[&str]) -> Result<Vec<String>> {
    if list.len() < 2 || list.len() > 10 {
        return Err(invalid("nameservers must have 2 to 10 host names"));
    }
    list.iter().map(|ns| text("nameserver", ns)).collect()
}

/// Fields of [`Domains::register`].
#[derive(Debug, Clone)]
pub struct RegisterParams<'a> {
    pub email: &'a str,
    /// Single label, e.g. `hello`.
    pub subdomain: &'a str,
    /// Suffix, e.g. `fj.kg`.
    pub domain: &'a str,
    /// 2 to 10 host names. [`crate::ZEREXA_DNS_NAMESERVERS`] hosts the domain on Zerexa DNS.
    pub nameservers: &'a [&'a str],
    /// `None` lets the server use its default (on).
    pub whois_privacy: Option<bool>,
}

/// Fields of [`Domains::update_nameservers`].
#[derive(Debug, Clone)]
pub struct UpdateNameserversParams<'a> {
    pub email: &'a str,
    pub fqdn: &'a str,
    pub nameservers: &'a [&'a str],
    pub whois_privacy: Option<bool>,
}

/// A DNS record to create or update.
#[derive(Debug, Clone, Default)]
pub struct DnsRecordInput {
    /// Full host name, or `@` for the apex of a hosted zone.
    pub name: String,
    /// A, AAAA, CNAME, MX, TXT, SRV, CAA, NS, HTTPS, SVCB, TLSA, SSHFP, NAPTR or LOC.
    pub record_type: String,
    pub content: String,
    /// 60 to 86400; `None` lets the server use 600.
    pub ttl: Option<u32>,
    /// MX and SRV only.
    pub priority: Option<u16>,
}

impl DnsRecordInput {
    fn to_json(&self) -> Result<Value> {
        let mut m = Map::new();
        m.insert(
            "name".into(),
            Value::String(text("record.name", &self.name)?),
        );
        m.insert(
            "type".into(),
            Value::String(text("record.record_type", &self.record_type)?),
        );
        m.insert(
            "content".into(),
            Value::String(text("record.content", &self.content)?),
        );
        if let Some(ttl) = self.ttl {
            m.insert("ttl".into(), json!(ttl));
        }
        if let Some(p) = self.priority {
            m.insert("priority".into(), json!(p));
        }
        Ok(Value::Object(m))
    }
}

/// Domains registered through this partner.
pub struct Domains<'a> {
    pub(crate) c: &'a Client,
}

impl Domains<'_> {
    /// Registers a Zerexa suffix domain. Safe to retry: a repeat returns `alreadyRegistered`.
    pub fn register(&self, p: &RegisterParams<'_>) -> Result<Value> {
        let mut body = json!({
            "email": email("email", p.email)?,
            "subdomain": text("subdomain", p.subdomain)?,
            "domain": text("domain", p.domain)?,
            "nameservers": nameservers(p.nameservers)?,
        });
        if let Some(w) = p.whois_privacy {
            body["whoisPrivacy"] = Value::Bool(w);
        }
        self.c
            .request(Method::Post, "register", &[], Some(&body), true)
    }

    pub fn list(&self, email_addr: &str) -> Result<Value> {
        self.c.request(
            Method::Get,
            "domains",
            &[("email", email("email", email_addr)?)],
            None,
            true,
        )
    }

    pub fn get(&self, email_addr: &str, fqdn: &str) -> Result<Value> {
        let q = [
            ("email", email("email", email_addr)?),
            ("fqdn", text("fqdn", fqdn)?),
        ];
        self.c.request(Method::Get, "domain", &q, None, true)
    }

    /// Replaces the nameservers, optionally switching WHOIS privacy too.
    pub fn update_nameservers(&self, p: &UpdateNameserversParams<'_>) -> Result<Value> {
        let mut body = json!({
            "email": email("email", p.email)?,
            "fqdn": text("fqdn", p.fqdn)?,
            "nameservers": nameservers(p.nameservers)?,
        });
        if let Some(w) = p.whois_privacy {
            body["whoisPrivacy"] = Value::Bool(w);
        }
        self.c
            .request(Method::Post, "update", &[], Some(&body), false)
    }

    pub fn set_whois_privacy(&self, email_addr: &str, fqdn: &str, enabled: bool) -> Result<Value> {
        let body = json!({"email": email("email", email_addr)?, "fqdn": text("fqdn", fqdn)?, "enabled": enabled});
        self.c
            .request(Method::Post, "whois-privacy", &[], Some(&body), false)
    }

    pub fn transfer(&self, email_addr: &str, fqdn: &str, recipient_email: &str) -> Result<Value> {
        let body = json!({
            "email": email("email", email_addr)?,
            "fqdn": text("fqdn", fqdn)?,
            "recipient_email": email("recipient_email", recipient_email)?,
        });
        self.c
            .request(Method::Post, "transfer", &[], Some(&body), false)
    }

    pub fn delete(&self, email_addr: &str, fqdn: &str) -> Result<Value> {
        let body = json!({"email": email("email", email_addr)?, "fqdn": text("fqdn", fqdn)?});
        self.c
            .request(Method::Post, "delete", &[], Some(&body), false)
    }
}

/// Records of a domain on Zerexa DNS, or of a hosted zone (pass the zone as `fqdn`).
pub struct Dns<'a> {
    pub(crate) c: &'a Client,
}

impl Dns<'_> {
    pub fn list(&self, email_addr: &str, fqdn: &str) -> Result<Value> {
        let q = [
            ("email", email("email", email_addr)?),
            ("fqdn", text("fqdn", fqdn)?),
        ];
        self.c.request(Method::Get, "dns/records", &q, None, true)
    }

    pub fn create(&self, email_addr: &str, fqdn: &str, record: &DnsRecordInput) -> Result<Value> {
        let body = json!({"email": email("email", email_addr)?, "fqdn": text("fqdn", fqdn)?, "action": "create", "record": record.to_json()?});
        self.c
            .request(Method::Post, "dns/records", &[], Some(&body), false)
    }

    /// The record name and type cannot change; delete and create instead.
    pub fn update(
        &self,
        email_addr: &str,
        fqdn: &str,
        id: &str,
        record: &DnsRecordInput,
    ) -> Result<Value> {
        let body = json!({
            "email": email("email", email_addr)?, "fqdn": text("fqdn", fqdn)?, "action": "update",
            "id": text("id", id)?, "record": record.to_json()?,
        });
        self.c
            .request(Method::Post, "dns/records", &[], Some(&body), false)
    }

    pub fn delete(&self, email_addr: &str, fqdn: &str, id: &str) -> Result<Value> {
        let body = json!({"email": email("email", email_addr)?, "fqdn": text("fqdn", fqdn)?, "action": "delete", "id": text("id", id)?});
        self.c
            .request(Method::Post, "dns/records", &[], Some(&body), false)
    }
}

/// Any domain hosted on Zerexa DNS through this partner.
pub struct HostedZones<'a> {
    pub(crate) c: &'a Client,
}

impl HostedZones<'_> {
    /// Hosts a domain on Zerexa DNS. The server does not check ownership: verify it first. Safe to retry.
    pub fn create(&self, email_addr: &str, domain: &str) -> Result<Value> {
        let body = json!({"email": email("email", email_addr)?, "domain": text("domain", domain)?});
        self.c
            .request(Method::Post, "hosted-zones", &[], Some(&body), true)
    }

    pub fn list(&self, email_addr: &str) -> Result<Value> {
        self.c.request(
            Method::Get,
            "hosted-zones",
            &[("email", email("email", email_addr)?)],
            None,
            true,
        )
    }

    pub fn get(&self, email_addr: &str, domain: &str) -> Result<Value> {
        let q = [
            ("email", email("email", email_addr)?),
            ("domain", text("domain", domain)?),
        ];
        self.c.request(Method::Get, "hosted-zone", &q, None, true)
    }

    pub fn transfer(&self, email_addr: &str, domain: &str, recipient_email: &str) -> Result<Value> {
        let body = json!({
            "email": email("email", email_addr)?,
            "domain": text("domain", domain)?,
            "recipient_email": email("recipient_email", recipient_email)?,
        });
        self.c.request(
            Method::Post,
            "hosted-zones/transfer",
            &[],
            Some(&body),
            false,
        )
    }

    pub fn delete(&self, email_addr: &str, domain: &str) -> Result<Value> {
        let body = json!({"email": email("email", email_addr)?, "domain": text("domain", domain)?});
        self.c
            .request(Method::Post, "hosted-zones/delete", &[], Some(&body), false)
    }
}
