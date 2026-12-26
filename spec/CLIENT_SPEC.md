# 客户端约定（所有语言）

各语言 SDK 都包装同一组服务端接口：`https://nic.fj.kg/api/<partnerId>/*`。为了让合作商换语言时行为一致，所有实现都遵守下面的约定。JavaScript 版（`js/`）是参考实现；Python、PHP、Go、Rust、C 版按同一约定实现，并用同一组请求对真实服务端做过校验。

## 配置

| 名称 | 默认值 | 说明 |
| --- | --- | --- |
| `partnerId` | 必填 | 1–32 位小写字母、数字或连字符，首字符为字母或数字 |
| `token` | 必填 | 入站 Token，以 `Authorization: Bearer <token>` 发送 |
| `baseUrl` | `https://nic.fj.kg` | 可带路径前缀，去掉末尾的 `/` |
| `timeoutMs` | `15000` | 单次请求超时 |
| `maxRetries` | `2` | 见下文重试规则 |

Token 不能出现在日志、字符串化输出或错误信息里。

## 方法

| 方法 | HTTP | 路径 | 参数位置 |
| --- | --- | --- | --- |
| `quota` | GET | `quota` | 查询串 `email`, `domain` |
| `domains.register` | POST | `register` | JSON `email`, `subdomain`, `domain`, `nameservers`（2–10）, `whoisPrivacy?` |
| `domains.list` | GET | `domains` | `email` |
| `domains.get` | GET | `domain` | `email`, `fqdn` |
| `domains.updateNameservers` | POST | `update` | `email`, `fqdn`, `nameservers`, `whoisPrivacy?` |
| `domains.setWhoisPrivacy` | POST | `whois-privacy` | `email`, `fqdn`, `enabled` |
| `domains.transfer` | POST | `transfer` | `email`, `fqdn`, `recipient_email` |
| `domains.delete` | POST | `delete` | `email`, `fqdn` |
| `dns.list` | GET | `dns/records` | `email`, `fqdn` |
| `dns.create` / `update` / `delete` | POST | `dns/records` | `email`, `fqdn`, `action`, `record`（create/update）, `id`（update/delete） |
| `hostedZones.create` | POST | `hosted-zones` | `email`, `domain` |
| `hostedZones.list` | GET | `hosted-zones` | `email` |
| `hostedZones.get` | GET | `hosted-zone` | `email`, `domain` |
| `hostedZones.transfer` | POST | `hosted-zones/transfer` | `email`, `domain`, `recipient_email` |
| `hostedZones.delete` | POST | `hosted-zones/delete` | `email`, `domain` |

方法名按各语言习惯调整（如 Python 用 `update_nameservers`），但必须一一对应。另外提供一个通用的 `request(method, path, query, body)`，用于尚未封装的新接口。

每种语言都提供 Zerexa DNS 的默认 NS 常量，即全部四台：`ns1.dns.zerexa.net`、`ns2.dns.zerexa.net`、`ns3.dns.zerexa.net`、`ns4.dns.zerexa.net`。服务端把其中任意 2 台以上视为 Zerexa DNS，但默认使用全部四台。

解析记录的 `type` 原样传给服务端，不在客户端限定取值；目前服务端支持 A、AAAA、CNAME、MX、TXT、SRV、CAA、NS、HTTPS、SVCB、TLSA、SSHFP、NAPTR、LOC。

## 错误

- **API 错误**：收到 HTTP 响应，但状态码不是 2xx，或响应体 `success` 为 `false`。携带 `status`、`code`（如 `DOMAIN_NOT_FOUND`，没有时为空）、`message`、`banned`（响应含 `banned: true`）、`retryAfterSeconds`（响应体或 `Retry-After` 头）、完整响应体。
- **网络错误**：没有收到响应，带一个是否超时的标记。
- 参数缺失或明显不合法时，在发请求前用该语言惯用的参数错误报告。

## 重试

最多重试 `maxRetries` 次：

- 响应码 `DOMAIN_BUSY` / `ACCOUNT_BUSY`：等待 `retryAfterSeconds`（上限 30 秒）后重试，任何方法都适用。
- 网络错误、超时、HTTP `502` / `504`、没有错误码的 `503`：**只对可安全重放的调用重试**，即所有 GET，以及 `domains.register` 和 `hostedZones.create`（服务端保证幂等）。
- 其他 POST 在网络错误后**不重发**，因为第一次请求可能已经生效。
- 没有 `retryAfterSeconds` 时用指数退避：500 ms、1 s、2 s……上限 30 秒。
- 调用方取消时立即停止，不再重试。

## 安全

- 能判断运行环境的语言（如浏览器 JavaScript）默认拒绝在客户端环境运行，需要显式开关才允许。
- 只接受 `https`（或本地开发用的 `http`）地址。
