# PHP SDK

Zerexa Domains 合作商 API（`/api/<合作商ID>/*`）的 PHP 客户端。支持 PHP 8.1+，没有依赖：有 `ext-curl` 时用 curl，否则用 PHP 自带的流。

> 入站 Token 能注册、转移、删除域名，只能放在你的服务端。

## 安装

不需要 Packagist 账号。在你项目的 `composer.json` 里加入发布包的地址（把 `0.0.1` 换成需要的版本）：

```json
{
    "repositories": [
        {
            "type": "package",
            "package": {
                "name": "zerexanet/zerexa-partner-sdk",
                "version": "0.0.1",
                "dist": {
                    "type": "zip",
                    "url": "https://github.com/ZerexaNet/ZerexaDomainsPartnerSdk/releases/download/php-v0.0.1/zerexa-partner-sdk-php-0.0.1.zip"
                },
                "autoload": { "psr-4": { "Zerexa\\PartnerSdk\\": "src/" } }
            }
        }
    ],
    "require": { "zerexanet/zerexa-partner-sdk": "0.0.1" }
}
```

然后 `composer install`。不用 Composer 时，下载并解压同一个 zip，`require 'autoload.php';` 即可。

## 快速开始

```php
use Zerexa\PartnerSdk\Client;
use Zerexa\PartnerSdk\ApiException;

$zerexa = new Client(partnerId: 'partner2', token: getenv('ZEREXA_PARTNER_TOKEN'));

$result = $zerexa->domains->register(
    email: 'user@example.com',
    subdomain: 'hello',
    domain: 'fj.kg',
    nameservers: Client::ZEREXA_DNS_NAMESERVERS,  // 使用 Zerexa DNS
);
echo $result['fqdn'];

try {
    $zerexa->domains->delete('user@example.com', 'hello.fj.kg');
} catch (ApiException $e) {
    if ($e->errorCode !== 'DOMAIN_NOT_FOUND') {   // 已不存在 = 删除已生效
        throw $e;
    }
}
```

## API

所有方法返回服务端 JSON 解码后的数组。

| 方法 | 参数 |
| --- | --- |
| `quota` | `$email`, `$domain` |
| `domains->register` | `$email`, `$subdomain`, `$domain`, `$nameservers`（2–10）, `?bool $whoisPrivacy` |
| `domains->list` / `get` | `$email`（, `$fqdn`） |
| `domains->updateNameservers` | `$email`, `$fqdn`, `$nameservers`, `?bool $whoisPrivacy` |
| `domains->setWhoisPrivacy` | `$email`, `$fqdn`, `bool $enabled` |
| `domains->transfer` | `$email`, `$fqdn`, `$recipientEmail` |
| `domains->delete` | `$email`, `$fqdn` |
| `dns->list` / `create` / `update` / `delete` | `$email`, `$fqdn`, `array $record`, `$id` |
| `hostedZones->create` / `list` / `get` / `transfer` / `delete` | `$email`, `$domain`, `$recipientEmail` |
| `request` | 尚未封装的接口 |

托管任意域名（`hostedZones->create`）服务端**不做所有权验证**，调用前请自己核实用户拥有该域名。

构造参数：`partnerId`、`token`、`baseUrl`（默认 `https://nic.fj.kg`）、`timeout`（秒，默认 15）、`maxRetries`（默认 2）、`userAgent`、`transport`（`curl` / `stream`）。

错误：`ApiException`（`status`、`errorCode`、`getMessage()`、`retryAfterSeconds`、`body`、`isBanned()`）和 `NetworkException`（`timeout`），参数错误抛 `InvalidArgumentException`。重试规则见 [`spec/CLIENT_SPEC.md`](../spec/CLIENT_SPEC.md)。客户端不跟随重定向，Token 不会出现在 `var_dump` / `print_r` 输出里。

## 开发

```bash
php tests/run.php
```
