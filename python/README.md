# zerexa-partner-sdk（Python）

Zerexa Domains 合作商 API（`/api/<合作商ID>/*`）的 Python 服务端客户端。只用标准库（`urllib`），没有任何依赖，支持 Python 3.9+，Linux / macOS / Windows 均已测试。

> 入站 Token 能注册、转移、删除域名，只能放在你的服务端。

## 安装

不需要 PyPI 账号，直接从 GitHub 安装（把 `0.0.1` 换成需要的版本）：

```bash
pip install https://github.com/ZerexaNet/ZerexaDomainsPartnerSdk/releases/download/python-v0.0.1/zerexa_partner_sdk-0.0.1-py3-none-any.whl
```

或按 Git 标签安装：

```bash
pip install "zerexa-partner-sdk @ git+https://github.com/ZerexaNet/ZerexaDomainsPartnerSdk@python-v0.0.1#subdirectory=python"
```

## 快速开始

```python
import os
from zerexa_partner_sdk import ZerexaPartnerClient, ZerexaApiError, ZEREXA_DNS_NAMESERVERS

zerexa = ZerexaPartnerClient(partner_id="partner2", token=os.environ["ZEREXA_PARTNER_TOKEN"])

result = zerexa.domains.register(
    email="user@example.com",
    subdomain="hello",
    domain="fj.kg",
    nameservers=ZEREXA_DNS_NAMESERVERS,   # 使用 Zerexa DNS，之后用 zerexa.dns 管理解析
)
print(result["fqdn"], result.get("alreadyRegistered", False))

try:
    zerexa.domains.delete(email="user@example.com", fqdn="hello.fj.kg")
except ZerexaApiError as e:
    if e.code != "DOMAIN_NOT_FOUND":   # 已不存在 = 删除已生效
        raise
```

## 方法

所有参数都是关键字参数，返回服务端的 JSON（`dict`）。

| 方法 | 参数 |
| --- | --- |
| `quota` | `email`, `domain` |
| `domains.register` | `email`, `subdomain`, `domain`, `nameservers`（2–10）, `whois_privacy=None` |
| `domains.list` / `domains.get` | `email`（, `fqdn`） |
| `domains.update_nameservers` | `email`, `fqdn`, `nameservers`, `whois_privacy=None` |
| `domains.set_whois_privacy` | `email`, `fqdn`, `enabled` |
| `domains.transfer` | `email`, `fqdn`, `recipient_email` |
| `domains.delete` | `email`, `fqdn` |
| `dns.list` / `create` / `update` / `delete` | `email`, `fqdn`, `record`（create/update）, `id`（update/delete） |
| `hosted_zones.create` / `list` / `get` / `transfer` / `delete` | `email`, `domain`, `recipient_email`（transfer） |
| `request` | 尚未封装的接口：`request("GET", "<路径>", query=..., body=..., idempotent=...)` |

托管任意域名（`hosted_zones.create`）服务端**不做所有权验证**，调用前请自己核实用户拥有该域名。

## 配置与错误

`ZerexaPartnerClient(partner_id, token, base_url="https://nic.fj.kg", timeout=15.0, max_retries=2, user_agent=None)`。

- `ZerexaApiError`：服务端返回了错误。属性 `status`、`code`、`message`、`banned`、`retry_after_seconds`、`body`。
- `ZerexaNetworkError`：没有收到响应；`timeout` 为 `True` 表示超时。
- 参数不合法时在发请求前抛 `ValueError`。

自动重试规则与其他语言一致，见 [`spec/CLIENT_SPEC.md`](../spec/CLIENT_SPEC.md)：`DOMAIN_BUSY` / `ACCOUNT_BUSY` 按 `retryAfterSeconds` 重试；网络错误只对 GET 和幂等的 `register`、`hosted_zones.create` 重试；其他 POST 不会重发。客户端不跟随重定向，避免把 Token 发到别的主机。

## 开发

```bash
PYTHONPATH=src python -m unittest discover -s tests -v
```
