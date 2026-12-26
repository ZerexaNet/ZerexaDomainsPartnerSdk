# Go SDK

Zerexa Domains 合作商 API（`/api/<合作商ID>/*`）的 Go 客户端。只用标准库，支持 Go 1.21+，Linux / macOS / Windows 均已测试。

> 入站 Token 能注册、转移、删除域名，只能放在你的服务端。

## 安装

Go 模块按 Git 标签发布，不需要任何账号：

```bash
go get github.com/ZerexaNet/ZerexaDomainsPartnerSdk/go@v0.0.1
```

## 快速开始

```go
import partnersdk "github.com/ZerexaNet/ZerexaDomainsPartnerSdk/go"

client, err := partnersdk.NewClient(partnersdk.Options{
	PartnerID: "partner2",
	Token:     os.Getenv("ZEREXA_PARTNER_TOKEN"),
})
if err != nil {
	log.Fatal(err)
}

res, err := client.Domains.Register(ctx, partnersdk.RegisterParams{
	Email:       "user@example.com",
	Subdomain:   "hello",
	Domain:      "fj.kg",
	Nameservers: partnersdk.ZerexaDNSNameservers(), // 使用 Zerexa DNS
})
var apiErr *partnersdk.APIError
switch {
case errors.As(err, &apiErr):
	log.Printf("API error %d %s: %s", apiErr.Status, apiErr.Code, apiErr.Message)
case err != nil:
	log.Fatal(err) // *partnersdk.NetworkError, or ErrInvalidArgument
default:
	log.Println(res.FQDN, res.AlreadyRegistered)
}
```

模块路径以 `/go` 结尾、包名是 `partnersdk`，所以导入时请写上别名。

## API

每个方法第一个参数是 `context.Context`，可用来取消请求（包括等待中的重试）。

| 方法 | 返回 |
| --- | --- |
| `client.Quota(ctx, email, domain)` | `*QuotaResponse` |
| `client.Domains.Register(ctx, RegisterParams)` | `*RegisterResponse` |
| `client.Domains.List(ctx, email)` / `Get(ctx, email, fqdn)` | `[]Domain` / `*Domain` |
| `client.Domains.UpdateNameservers(ctx, UpdateNameserversParams)` | `*Domain` |
| `client.Domains.SetWhoisPrivacy(ctx, email, fqdn, enabled)` | `*WhoisPrivacyResult` |
| `client.Domains.Transfer(ctx, email, fqdn, recipientEmail)` | `*TransferResult` |
| `client.Domains.Delete(ctx, email, fqdn)` | `error` |
| `client.DNS.List` / `Create` / `Update` / `Delete` | `*DNSRecords` |
| `client.HostedZones.Create` / `List` / `Get` / `Transfer` / `Delete` | 托管区 |
| `client.Request(ctx, method, path, query, body, idempotent, out)` | 尚未封装的接口 |

带 `Raw` 字段的返回类型保留了原始 JSON，可读取未建模的字段。`Options.MaxRetries` 为 0 时用默认值 2，负数表示不重试。

托管任意域名（`HostedZones.Create`）服务端**不做所有权验证**，调用前请自己核实用户拥有该域名。

错误：`*APIError`（`Status`、`Code`、`Message`、`Banned`、`RetryAfterSeconds`、`Body`）、`*NetworkError`（`Timeout`），参数错误包装 `ErrInvalidArgument`。重试规则见 [`spec/CLIENT_SPEC.md`](../spec/CLIENT_SPEC.md)。默认客户端不跟随重定向；自定义 `HTTPClient` 时请保持这一点。

## 开发

```bash
go test -race ./...
```
