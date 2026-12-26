# zerexa-partner-sdk

Zerexa Domains 合作商 API（`/api/<合作商ID>/*`）的服务端客户端。合作商用它在自己的服务端为用户注册、管理 Zerexa Domains 域名，以及把任意域名托管到 Zerexa DNS。

- 零依赖，单文件源码，只用 Web 标准的 `fetch`。
- 已实测：Node.js 18+、Deno、Bun、Cloudflare Workers；其他基于 `fetch` 的边缘运行时（Vercel / Netlify Edge 等）同样适用。
- ESM `import` 与 CommonJS `require` 都可用，自带 TypeScript 类型。
- 接口说明见 [Zerexa Domains API 文档的「合作商接入」部分](https://nic.fj.kg/api.html#partner)，多语言约定见 [`spec/CLIENT_SPEC.md`](../spec/CLIENT_SPEC.md)。

> **入站 Token 只能放在服务端。** 它能注册、转移、删除域名，放进网页等于交给每个访客。客户端在浏览器页面里默认拒绝创建，除非显式传 `dangerouslyAllowBrowser: true`。

## 安装

每个版本都会自动发布到 [GitHub Releases](https://github.com/ZerexaNet/ZerexaDomainsPartnerSdk/releases)（标签 `js-v<版本号>`），不需要 npm 账号。下面以 `0.0.1` 为例，换成你要的版本号即可。

Node.js / Bun / Cloudflare Workers 项目：

```bash
npm install https://github.com/ZerexaNet/ZerexaDomainsPartnerSdk/releases/download/js-v0.0.1/zerexa-partner-sdk-0.0.1.tgz
```

Deno 直接按网址导入（jsDelivr 会按 Git 标签提供带正确类型的文件）：

```js
import { ZerexaPartnerClient } from 'https://cdn.jsdelivr.net/gh/ZerexaNet/ZerexaDomainsPartnerSdk@js-v0.0.1/js/src/index.js';
```

也可以把 `src/index.js` 单文件复制进项目，它没有任何依赖。

如果之后发布到了 npm，也可以用 `npm install zerexa-partner-sdk`。

## 快速开始

```js
import { ZerexaPartnerClient, ZEREXA_DNS_NAMESERVERS } from 'zerexa-partner-sdk';

const zerexa = new ZerexaPartnerClient({
  partnerId: 'partner2',                       // 后台为你设置的合作商 ID
  token: process.env.ZEREXA_PARTNER_TOKEN      // 后台为你设置的入站 Token
});

const result = await zerexa.domains.register({
  email: 'user@example.com',
  subdomain: 'hello',
  domain: 'fj.kg',
  nameservers: [...ZEREXA_DNS_NAMESERVERS],    // 使用 Zerexa DNS 托管，之后用 zerexa.dns 管理解析
  whoisPrivacy: true
});
console.log(result.fqdn, result.alreadyRegistered === true ? '(已注册过)' : '');
```

### 各运行时写法

**Node.js（CommonJS）**

```js
const { ZerexaPartnerClient } = require('zerexa-partner-sdk');
```

**Deno**

```js
import { ZerexaPartnerClient } from 'https://cdn.jsdelivr.net/gh/ZerexaNet/ZerexaDomainsPartnerSdk@js-v0.0.1/js/src/index.js';
const zerexa = new ZerexaPartnerClient({ partnerId: 'partner2', token: Deno.env.get('ZEREXA_PARTNER_TOKEN') });
```

**Bun**：与 Node.js 相同，`import` 或 `require` 均可。

**Cloudflare Workers**：把 Token 存为 Secret（`wrangler secret put ZEREXA_PARTNER_TOKEN`），在请求里创建客户端：

```js
import { ZerexaPartnerClient } from 'zerexa-partner-sdk';

export default {
  async fetch(request, env) {
    const zerexa = new ZerexaPartnerClient({ partnerId: 'partner2', token: env.ZEREXA_PARTNER_TOKEN });
    const { domains } = await zerexa.domains.list({ email: 'user@example.com' });
    return Response.json(domains);
  }
};
```

## 配置项

| 选项 | 默认值 | 说明 |
| --- | --- | --- |
| `partnerId` | 必填 | 合作商 ID，即 `/api/<partnerId>/` 路径段 |
| `token` | 必填 | 该合作商的入站 Token |
| `baseUrl` | `https://nic.fj.kg` | 接口地址，可带路径前缀 |
| `timeoutMs` | `15000` | 每次请求的超时 |
| `maxRetries` | `2` | 自动重试次数（规则见下） |
| `fetch` | 全局 `fetch` | 自定义实现，例如加代理或测试替身 |
| `userAgent` | — | 追加到 SDK 自带的 User-Agent 后面 |
| `dangerouslyAllowBrowser` | `false` | 允许在浏览器页面里使用（会暴露 Token） |

每个方法的第二个参数可传 `{ signal }`，用 `AbortController` 取消请求（包括正在等待的重试）。

## 方法与接口对照

| 方法 | 接口 | 参数 |
| --- | --- | --- |
| `quota(p)` | `GET /quota` | `email`, `domain` |
| `domains.register(p)` | `POST /register` | `email`, `subdomain`, `domain`, `nameservers`（2–10）, `whoisPrivacy?` |
| `domains.list(p)` | `GET /domains` | `email` |
| `domains.get(p)` | `GET /domain` | `email`, `fqdn` |
| `domains.updateNameservers(p)` | `POST /update` | `email`, `fqdn`, `nameservers`, `whoisPrivacy?` |
| `domains.setWhoisPrivacy(p)` | `POST /whois-privacy` | `email`, `fqdn`, `enabled` |
| `domains.transfer(p)` | `POST /transfer` | `email`, `fqdn`, `recipientEmail` |
| `domains.delete(p)` | `POST /delete` | `email`, `fqdn` |
| `dns.list(p)` | `GET /dns/records` | `email`, `fqdn` |
| `dns.create(p)` | `POST /dns/records` | `email`, `fqdn`, `record` |
| `dns.update(p)` | `POST /dns/records` | `email`, `fqdn`, `id`, `record`（不能改名称和类型） |
| `dns.delete(p)` | `POST /dns/records` | `email`, `fqdn`, `id` |
| `hostedZones.create(p)` | `POST /hosted-zones` | `email`, `domain` |
| `hostedZones.list(p)` | `GET /hosted-zones` | `email` |
| `hostedZones.get(p)` | `GET /hosted-zone` | `email`, `domain` |
| `hostedZones.transfer(p)` | `POST /hosted-zones/transfer` | `email`, `domain`, `recipientEmail` |
| `hostedZones.delete(p)` | `POST /hosted-zones/delete` | `email`, `domain` |

所有方法返回服务端的 JSON 响应体。`record` 的字段为 `name`（完整主机名，托管区根记录可用 `@`）、`type`、`content`、`ttl`（60–86400）、`priority`（MX/SRV）。

> **托管任意域名不做所有权验证。** 调用 `hostedZones.create` 前，你必须自己核实用户确实拥有该域名；开通后用户需把域名 NS 改为响应里的 `nameservers`，解析才生效。

尚未封装的新接口可以用 `zerexa.request('GET' | 'POST', '<路径>', { query, body })` 直接调用。

## 错误处理

```js
import { ZerexaApiError, ZerexaNetworkError } from 'zerexa-partner-sdk';

try {
  await zerexa.domains.delete({ email, fqdn });
} catch (error) {
  if (error instanceof ZerexaApiError) {
    // 服务端返回了错误：error.status、error.code（如 DOMAIN_NOT_FOUND、EMAIL_MISMATCH）、
    // error.banned（账号被封禁）、error.retryAfterSeconds、error.body（完整响应体）
    if (error.code === 'DOMAIN_NOT_FOUND') return; // 删除已生效
  } else if (error instanceof ZerexaNetworkError) {
    // 没有收到响应：error.timeout 为 true 表示超时
  }
  throw error;
}
```

参数缺失或格式明显不对时，方法会直接抛出 `TypeError`，不会发出请求。

## 自动重试

只在确定安全时自动重试，最多 `maxRetries` 次：

- `409 DOMAIN_BUSY` / `ACCOUNT_BUSY`：按响应的 `retryAfterSeconds` 等待后重试。
- 网络失败、超时、`502` / `504`、无错误码的 `503`：只对可安全重放的调用重试，即所有 GET，以及文档明确幂等的 `domains.register` 和 `hostedZones.create`。
- 其他 POST（转移、删除、改 NS、增删改解析）在网络失败时**不会**重发，因为第一次可能已经生效。请先用 `get` / `list` 确认状态再决定是否重试。

## 开发

```bash
npm run build   # 由 src/index.js 生成 dist/index.cjs
npm test        # 检查 dist 是否最新，并运行单元测试
npm run smoke   # 只用 Web 标准 API 的冒烟测试，CI 里也会用 Deno 和 Bun 运行
```

发布新版本见仓库根目录的 README。
