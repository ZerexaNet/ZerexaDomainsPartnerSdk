# zerexa-partner-sdk（Rust）

Zerexa Domains 合作商 API（`/api/<合作商ID>/*`）的 Rust 客户端。阻塞式，基于 `ureq` + rustls（不依赖系统 OpenSSL），支持 Rust 1.85+，Linux / macOS / Windows 均已测试。

> 入站 Token 能注册、转移、删除域名，只能放在你的服务端。

## 安装

不需要 crates.io 账号，按 Git 标签引用：

```toml
[dependencies]
zerexa-partner-sdk = { git = "https://github.com/ZerexaNet/ZerexaDomainsPartnerSdk", tag = "rust-v0.0.1" }
```

## 快速开始

```rust
use zerexa_partner_sdk::{Client, Error, RegisterParams, ZEREXA_DNS_NAMESERVERS};

let client = Client::builder("partner2", std::env::var("ZEREXA_PARTNER_TOKEN")?).build()?;

let result = client.domains().register(&RegisterParams {
    email: "user@example.com",
    subdomain: "hello",
    domain: "fj.kg",
    nameservers: &ZEREXA_DNS_NAMESERVERS, // 使用 Zerexa DNS
    whois_privacy: None,
})?;
println!("{}", result["fqdn"]);

match client.domains().delete("user@example.com", "hello.fj.kg") {
    Err(e) if e.code() == Some("DOMAIN_NOT_FOUND") => {} // 已不存在 = 删除已生效
    other => { other?; }
}
```

在 async 代码里使用时，请放进 `tokio::task::spawn_blocking` 之类的阻塞任务中。

## API

返回值是 `serde_json::Value`（已 re-export 为 `zerexa_partner_sdk::Value`）。

| 方法 | 参数 |
| --- | --- |
| `client.quota(email, domain)` | |
| `client.domains().register(&RegisterParams)` | `nameservers` 2–10 个 |
| `client.domains().list(email)` / `get(email, fqdn)` | |
| `client.domains().update_nameservers(&UpdateNameserversParams)` | |
| `client.domains().set_whois_privacy(email, fqdn, enabled)` | |
| `client.domains().transfer(email, fqdn, recipient_email)` / `delete(email, fqdn)` | |
| `client.dns().list` / `create` / `update` / `delete` | `&DnsRecordInput`、记录 `id` |
| `client.hosted_zones().create` / `list` / `get` / `transfer` / `delete` | |
| `client.request(Method, path, query, body, idempotent)` | 尚未封装的接口 |

托管任意域名（`hosted_zones().create`）服务端**不做所有权验证**，调用前请自己核实用户拥有该域名。

构造：`Client::builder(partner_id, token)` 之后可设 `.base_url()`、`.timeout()`、`.max_retries()`、`.user_agent()`、`.env_proxy(false)`（默认使用 `HTTPS_PROXY` 等代理变量）。

错误：`Error::Api(ApiError)`（`status`、`code`、`message`、`banned`、`retry_after_seconds`、`body`）、`Error::Network(NetworkError)`（`timeout`）、`Error::InvalidArgument`。重试规则见 [`spec/CLIENT_SPEC.md`](../spec/CLIENT_SPEC.md)。客户端不跟随重定向，`Debug` 输出不含 Token。

## 开发

```bash
cargo test
cargo clippy --all-targets -- -D warnings
```
