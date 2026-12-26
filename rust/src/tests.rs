//! Tests against a real local HTTP server (std TcpListener), so ureq's real request path runs.

use crate::*;
use serde_json::json;
use std::collections::HashMap;
use std::io::{BufRead, BufReader, Read, Write};
use std::net::{TcpListener, TcpStream};
use std::sync::{Arc, Mutex};
use std::thread;
use std::time::Duration;

const TOKEN: &str = "secret-inbound-token";

#[derive(Clone)]
struct Reply {
    status: u16,
    body: String,
    headers: Vec<(String, String)>,
    delay: Duration,
}

fn reply(status: u16, body: Value) -> Reply {
    Reply {
        status,
        body: body.to_string(),
        headers: vec![],
        delay: Duration::ZERO,
    }
}

fn ok() -> Reply {
    reply(200, json!({"success": true}))
}

#[derive(Debug, Clone)]
struct Call {
    method: String,
    path: String,
    query: HashMap<String, String>,
    headers: HashMap<String, String>,
    body: Option<Value>,
}

struct Stub {
    url: String,
    replies: Arc<Mutex<Vec<Reply>>>,
    calls: Arc<Mutex<Vec<Call>>>,
}

impl Stub {
    fn new() -> Stub {
        let listener = TcpListener::bind("127.0.0.1:0").unwrap();
        let url = format!("http://{}", listener.local_addr().unwrap());
        let replies: Arc<Mutex<Vec<Reply>>> = Arc::new(Mutex::new(vec![ok()]));
        let calls: Arc<Mutex<Vec<Call>>> = Arc::new(Mutex::new(vec![]));
        let (r, c) = (replies.clone(), calls.clone());
        thread::spawn(move || {
            for stream in listener.incoming().flatten() {
                let (r, c) = (r.clone(), c.clone());
                thread::spawn(move || handle(stream, r, c));
            }
        });
        Stub {
            url,
            replies,
            calls,
        }
    }

    fn set(&self, replies: Vec<Reply>) {
        *self.replies.lock().unwrap() = replies;
        self.calls.lock().unwrap().clear();
    }

    fn calls(&self) -> Vec<Call> {
        self.calls.lock().unwrap().clone()
    }
}

fn decode(s: &str) -> String {
    let bytes = s.as_bytes();
    let mut out = Vec::new();
    let mut i = 0;
    while i < bytes.len() {
        if bytes[i] == b'%' && i + 2 < bytes.len() {
            out.push(u8::from_str_radix(&s[i + 1..i + 3], 16).unwrap());
            i += 3;
        } else {
            out.push(if bytes[i] == b'+' { b' ' } else { bytes[i] });
            i += 1;
        }
    }
    String::from_utf8(out).unwrap()
}

fn handle(stream: TcpStream, replies: Arc<Mutex<Vec<Reply>>>, calls: Arc<Mutex<Vec<Call>>>) {
    let mut reader = BufReader::new(stream.try_clone().unwrap());
    let mut line = String::new();
    if reader.read_line(&mut line).unwrap_or(0) == 0 {
        return;
    }
    let mut parts = line.split_whitespace();
    let method = parts.next().unwrap_or("").to_string();
    let target = parts.next().unwrap_or("").to_string();
    let mut headers = HashMap::new();
    loop {
        let mut h = String::new();
        reader.read_line(&mut h).unwrap();
        let h = h.trim_end();
        if h.is_empty() {
            break;
        }
        if let Some((k, v)) = h.split_once(':') {
            headers.insert(k.trim().to_lowercase(), v.trim().to_string());
        }
    }
    let len: usize = headers
        .get("content-length")
        .and_then(|v| v.parse().ok())
        .unwrap_or(0);
    let mut raw = vec![0; len];
    reader.read_exact(&mut raw).unwrap();
    let (path, qs) = target.split_once('?').unwrap_or((&target, ""));
    let query = qs
        .split('&')
        .filter(|p| !p.is_empty())
        .filter_map(|p| p.split_once('='))
        .map(|(k, v)| (decode(k), decode(v)))
        .collect();
    calls.lock().unwrap().push(Call {
        method,
        path: path.to_string(),
        query,
        headers,
        body: if raw.is_empty() {
            None
        } else {
            serde_json::from_slice(&raw).ok()
        },
    });
    let rep = {
        let mut r = replies.lock().unwrap();
        if r.len() > 1 {
            r.remove(0)
        } else {
            r[0].clone()
        }
    };
    thread::sleep(rep.delay);
    let mut out = stream;
    let mut head = format!(
        "HTTP/1.1 {} X\r\nContent-Type: application/json\r\nContent-Length: {}\r\nConnection: close\r\n",
        rep.status,
        rep.body.len()
    );
    for (k, v) in &rep.headers {
        head.push_str(&format!("{k}: {v}\r\n"));
    }
    head.push_str("\r\n");
    let _ = out.write_all(head.as_bytes());
    let _ = out.write_all(rep.body.as_bytes());
}

fn client(
    stub_url: &str,
    sleeps: &Arc<Mutex<Vec<Duration>>>,
    f: impl FnOnce(ClientBuilder) -> ClientBuilder,
) -> Client {
    let s = sleeps.clone();
    f(Client::builder("acme", TOKEN)
        .base_url(stub_url)
        .env_proxy(false)
        .sleep_fn(move |d| s.lock().unwrap().push(d)))
    .build()
    .unwrap()
}

fn plain(stub: &Stub) -> Client {
    client(&stub.url, &Arc::new(Mutex::new(vec![])), |b| b)
}

#[test]
#[allow(clippy::type_complexity)] // a table of closures and expectations
fn every_method_hits_the_documented_endpoint() {
    let stub = Stub::new();
    let e = "u@example.com";
    let fqdn = "hello.fj.kg";
    let rec = DnsRecordInput {
        name: "www.hello.fj.kg".into(),
        record_type: "A".into(),
        content: "192.0.2.9".into(),
        ttl: Some(600),
        priority: None,
    };
    let rec_json =
        json!({"name": "www.hello.fj.kg", "type": "A", "content": "192.0.2.9", "ttl": 600});
    type Run = Box<dyn Fn(&Client) -> Result<Value>>;
    let cases: Vec<(Run, &str, &str, Vec<(&str, &str)>, Option<Value>)> = vec![
        (
            Box::new(|c| c.quota("U@Example.com", "fj.kg")),
            "GET",
            "quota",
            vec![("email", e), ("domain", "fj.kg")],
            None,
        ),
        (
            Box::new(|c| {
                c.domains().register(&RegisterParams {
                    email: e,
                    subdomain: "hello",
                    domain: "fj.kg",
                    nameservers: &ZEREXA_DNS_NAMESERVERS,
                    whois_privacy: Some(false),
                })
            }),
            "POST",
            "register",
            vec![],
            Some(
                json!({"email": e, "subdomain": "hello", "domain": "fj.kg", "nameservers": ZEREXA_DNS_NAMESERVERS, "whoisPrivacy": false}),
            ),
        ),
        (
            Box::new(|c| c.domains().list(e)),
            "GET",
            "domains",
            vec![("email", e)],
            None,
        ),
        (
            Box::new(|c| c.domains().get(e, fqdn)),
            "GET",
            "domain",
            vec![("email", e), ("fqdn", fqdn)],
            None,
        ),
        (
            Box::new(|c| {
                c.domains().update_nameservers(&UpdateNameserversParams {
                    email: e,
                    fqdn,
                    nameservers: &["a.example.net", "b.example.net"],
                    whois_privacy: None,
                })
            }),
            "POST",
            "update",
            vec![],
            Some(
                json!({"email": e, "fqdn": fqdn, "nameservers": ["a.example.net", "b.example.net"]}),
            ),
        ),
        (
            Box::new(|c| c.domains().set_whois_privacy(e, fqdn, false)),
            "POST",
            "whois-privacy",
            vec![],
            Some(json!({"email": e, "fqdn": fqdn, "enabled": false})),
        ),
        (
            Box::new(|c| c.domains().transfer(e, fqdn, "v@example.com")),
            "POST",
            "transfer",
            vec![],
            Some(json!({"email": e, "fqdn": fqdn, "recipient_email": "v@example.com"})),
        ),
        (
            Box::new(|c| c.domains().delete(e, fqdn)),
            "POST",
            "delete",
            vec![],
            Some(json!({"email": e, "fqdn": fqdn})),
        ),
        (
            Box::new(|c| c.dns().list(e, fqdn)),
            "GET",
            "dns/records",
            vec![("email", e), ("fqdn", fqdn)],
            None,
        ),
        (
            Box::new({
                let r = rec.clone();
                move |c| c.dns().create(e, fqdn, &r)
            }),
            "POST",
            "dns/records",
            vec![],
            Some(json!({"email": e, "fqdn": fqdn, "action": "create", "record": rec_json.clone()})),
        ),
        (
            Box::new({
                let r = rec.clone();
                move |c| c.dns().update(e, fqdn, "7", &r)
            }),
            "POST",
            "dns/records",
            vec![],
            Some(
                json!({"email": e, "fqdn": fqdn, "action": "update", "id": "7", "record": rec_json.clone()}),
            ),
        ),
        (
            Box::new(|c| c.dns().delete(e, fqdn, "7")),
            "POST",
            "dns/records",
            vec![],
            Some(json!({"email": e, "fqdn": fqdn, "action": "delete", "id": "7"})),
        ),
        (
            Box::new(|c| c.hosted_zones().create(e, "example.com")),
            "POST",
            "hosted-zones",
            vec![],
            Some(json!({"email": e, "domain": "example.com"})),
        ),
        (
            Box::new(|c| c.hosted_zones().list(e)),
            "GET",
            "hosted-zones",
            vec![("email", e)],
            None,
        ),
        (
            Box::new(|c| c.hosted_zones().get(e, "example.com")),
            "GET",
            "hosted-zone",
            vec![("email", e), ("domain", "example.com")],
            None,
        ),
        (
            Box::new(|c| c.hosted_zones().transfer(e, "example.com", "v@example.com")),
            "POST",
            "hosted-zones/transfer",
            vec![],
            Some(json!({"email": e, "domain": "example.com", "recipient_email": "v@example.com"})),
        ),
        (
            Box::new(|c| c.hosted_zones().delete(e, "example.com")),
            "POST",
            "hosted-zones/delete",
            vec![],
            Some(json!({"email": e, "domain": "example.com"})),
        ),
    ];
    for (run, method, path, query, body) in cases {
        stub.set(vec![ok()]);
        run(&plain(&stub)).unwrap();
        let calls = stub.calls();
        assert_eq!(calls.len(), 1, "{path}");
        let got = &calls[0];
        assert_eq!(got.method, method, "{path}");
        assert_eq!(got.path, format!("/api/acme/{path}"));
        let want: HashMap<String, String> = query
            .into_iter()
            .map(|(k, v)| (k.to_string(), v.to_string()))
            .collect();
        assert_eq!(got.query, want, "{path} query");
        assert_eq!(got.body, body, "{path} body");
        assert_eq!(got.headers["authorization"], format!("Bearer {TOKEN}"));
        assert_eq!(
            got.headers["user-agent"],
            format!("zerexa-partner-sdk-rust/{VERSION}")
        );
        assert_eq!(
            got.headers.get("content-type").map(String::as_str),
            body.as_ref().map(|_| "application/json"),
            "{path} content-type"
        );
    }
}

#[test]
fn api_error_fields() {
    let stub = Stub::new();
    stub.set(vec![reply(
        403,
        json!({"success": false, "code": "EMAIL_MISMATCH", "error": "mismatch", "banned": true}),
    )]);
    match plain(&stub).domains().get("u@example.com", "x.fj.kg") {
        Err(Error::Api(e)) => {
            assert_eq!(
                (e.status, e.code.as_deref(), e.message.as_str(), e.banned),
                (403, Some("EMAIL_MISMATCH"), "mismatch", true)
            );
            assert!(e.body.is_some());
        }
        other => panic!("{other:?}"),
    }
}

#[test]
fn success_false_and_non_json() {
    let stub = Stub::new();
    stub.set(vec![reply(
        200,
        json!({"success": false, "code": "X", "error": "nope"}),
    )]);
    let err = plain(&stub).domains().list("u@example.com").unwrap_err();
    assert!(matches!(&err, Error::Api(e) if e.status == 200 && e.code.as_deref() == Some("X")));
    stub.set(vec![Reply {
        status: 400,
        body: "<html>bad</html>".into(),
        headers: vec![],
        delay: Duration::ZERO,
    }]);
    let err = plain(&stub).domains().list("u@example.com").unwrap_err();
    assert!(
        matches!(&err, Error::Api(e) if e.status == 400 && e.code.is_none() && e.body.is_none()),
        "{err:?}"
    );
}

#[test]
fn busy_is_retried_after_retry_after_seconds() {
    let stub = Stub::new();
    stub.set(vec![
        reply(409, json!({"success": false, "code": "DOMAIN_BUSY", "error": "busy", "retryAfterSeconds": 3})),
        reply(200, json!({"success": true, "alreadyRegistered": true})),
    ]);
    let sleeps = Arc::new(Mutex::new(vec![]));
    let res = client(&stub.url, &sleeps, |b| b)
        .domains()
        .register(&RegisterParams {
            email: "u@example.com",
            subdomain: "a",
            domain: "fj.kg",
            nameservers: &["a.x.net", "b.x.net"],
            whois_privacy: None,
        })
        .unwrap();
    assert_eq!(res["alreadyRegistered"], json!(true));
    assert_eq!(stub.calls().len(), 2);
    assert_eq!(*sleeps.lock().unwrap(), vec![Duration::from_secs(3)]);
}

#[test]
fn busy_stops_after_max_retries() {
    let stub = Stub::new();
    stub.set(vec![Reply {
        status: 409,
        body: json!({"success": false, "code": "ACCOUNT_BUSY", "error": "busy"}).to_string(),
        headers: vec![("Retry-After".into(), "0".into())],
        delay: Duration::ZERO,
    }]);
    let err = plain(&stub).domains().list("u@example.com").unwrap_err();
    assert!(
        matches!(&err, Error::Api(e) if e.code.as_deref() == Some("ACCOUNT_BUSY") && e.retry_after_seconds == Some(0.0))
    );
    assert_eq!(stub.calls().len(), 3);
}

#[test]
fn transient_502_retried_for_get_but_coded_503_not() {
    let stub = Stub::new();
    stub.set(vec![
        reply(
            502,
            json!({"success": false, "code": "DNS_PROVIDER_ERROR", "error": "up"}),
        ),
        ok(),
    ]);
    let sleeps = Arc::new(Mutex::new(vec![]));
    client(&stub.url, &sleeps, |b| b.max_retries(1))
        .dns()
        .list("u@example.com", "a.fj.kg")
        .unwrap();
    assert_eq!(stub.calls().len(), 2);
    assert_eq!(*sleeps.lock().unwrap(), vec![Duration::from_millis(500)]);
    stub.set(vec![reply(
        503,
        json!({"success": false, "code": "NOXC_NOT_CONFIGURED", "error": "off"}),
    )]);
    assert!(client(&stub.url, &sleeps, |b| b.max_retries(3))
        .domains()
        .list("u@example.com")
        .is_err());
    assert_eq!(stub.calls().len(), 1);
}

#[test]
fn network_failures_retry_only_idempotent_calls() {
    let dead = "http://127.0.0.1:9";
    let sleeps = Arc::new(Mutex::new(vec![]));
    let err = client(dead, &sleeps, |b| b)
        .domains()
        .list("u@example.com")
        .unwrap_err();
    assert!(matches!(&err, Error::Network(n) if !n.timeout), "{err:?}");
    assert_eq!(
        *sleeps.lock().unwrap(),
        vec![Duration::from_millis(500), Duration::from_secs(1)]
    );
    let sleeps2 = Arc::new(Mutex::new(vec![]));
    assert!(matches!(
        client(dead, &sleeps2, |b| b)
            .domains()
            .delete("u@example.com", "a.fj.kg"),
        Err(Error::Network(_))
    ));
    assert!(
        sleeps2.lock().unwrap().is_empty(),
        "delete must never be resent"
    );
}

#[test]
fn timeout_is_reported() {
    let stub = Stub::new();
    stub.set(vec![Reply {
        delay: Duration::from_millis(800),
        ..ok()
    }]);
    let sleeps = Arc::new(Mutex::new(vec![]));
    let err = client(&stub.url, &sleeps, |b| {
        b.timeout(Duration::from_millis(100)).max_retries(0)
    })
    .domains()
    .list("u@example.com")
    .unwrap_err();
    assert!(matches!(&err, Error::Network(n) if n.timeout), "{err:?}");
}

#[test]
fn redirects_are_not_followed() {
    let stub = Stub::new();
    stub.set(vec![Reply {
        status: 302,
        body: "{}".into(),
        headers: vec![("Location".into(), "http://127.0.0.1:9/steal".into())],
        delay: Duration::ZERO,
    }]);
    let err = plain(&stub).domains().list("u@example.com").unwrap_err();
    assert!(matches!(&err, Error::Api(e) if e.status == 302), "{err:?}");
    assert_eq!(stub.calls().len(), 1);
}

#[test]
fn invalid_arguments_fail_before_any_request() {
    let stub = Stub::new();
    stub.set(vec![ok()]);
    let c = plain(&stub);
    let results = vec![
        c.domains().list("not-an-email"),
        c.domains().register(&RegisterParams {
            email: "u@example.com",
            subdomain: "a",
            domain: "fj.kg",
            nameservers: &["one"],
            whois_privacy: None,
        }),
        c.dns()
            .update("u@example.com", "a.fj.kg", "", &DnsRecordInput::default()),
        c.dns().create(
            "u@example.com",
            "a.fj.kg",
            &DnsRecordInput {
                name: "a".into(),
                ..Default::default()
            },
        ),
        c.domains().transfer("u@example.com", "a.fj.kg", ""),
    ];
    for r in results {
        assert!(matches!(r, Err(Error::InvalidArgument(_))), "{r:?}");
    }
    assert!(stub.calls().is_empty());
}

#[test]
fn builder_validation() {
    for b in [
        Client::builder("Bad_ID", TOKEN),
        Client::builder("acme", " "),
        Client::builder("acme", TOKEN).base_url("ftp://x"),
        Client::builder("acme", TOKEN).timeout(Duration::ZERO),
    ] {
        assert!(matches!(b.build(), Err(Error::InvalidArgument(_))));
    }
}

#[test]
fn token_not_in_debug_output() {
    let c = Client::builder("acme", TOKEN).build().unwrap();
    assert!(!format!("{c:?} {c:#?}").contains(TOKEN));
}

#[test]
fn base_url_with_path_prefix() {
    let stub = Stub::new();
    stub.set(vec![ok()]);
    let sleeps = Arc::new(Mutex::new(vec![]));
    client(&format!("{}/prefix/", stub.url), &sleeps, |b| b)
        .domains()
        .list("u@example.com")
        .unwrap();
    assert_eq!(stub.calls()[0].path, "/prefix/api/acme/domains");
}
