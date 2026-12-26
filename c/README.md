# C SDK

Zerexa Domains 合作商 API（`/api/<合作商ID>/*`）的 C 客户端。C99，只依赖 libcurl。在 Linux（gcc、clang）和 macOS 上测试；代码对 Windows 做了兼容处理，但 Windows 还没有加入 CI。

> 入站 Token 能注册、转移、删除域名，只能放在你的服务端。

## 安装

从 [GitHub Releases](https://github.com/ZerexaNet/ZerexaDomainsPartnerSdk/releases) 下载源码包（把 `0.0.1` 换成需要的版本）：

```bash
curl -LO https://github.com/ZerexaNet/ZerexaDomainsPartnerSdk/releases/download/c-v0.0.1/zerexa-partner-sdk-c-0.0.1.tar.gz
tar xzf zerexa-partner-sdk-c-0.0.1.tar.gz && cd zerexa-partner-sdk-c-0.0.1
cmake -S . -B build && cmake --build build && cmake --install build
```

之后在 CMake 项目里：

```cmake
find_package(zerexa_partner REQUIRED)
target_link_libraries(your_app PRIVATE zerexa::zerexa_partner)
```

也可以用 pkg-config（`pkg-config --cflags --libs zerexa_partner`），或在没有 CMake 的系统上直接 `make`。需要先安装 libcurl 开发包（如 `libcurl4-openssl-dev`）。

## 快速开始

```c
#include <stdio.h>
#include <stdlib.h>
#include <zerexa_partner.h>

int main(void) {
    zerexa_global_init();

    zerexa_options o;
    zerexa_options_init(&o);
    o.partner_id = "partner2";
    o.token = getenv("ZEREXA_PARTNER_TOKEN");

    zerexa_client *c = NULL;
    char err[256];
    if (zerexa_client_new(&o, &c, err, sizeof err) != ZEREXA_OK) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }

    const char *ns[] = ZEREXA_DNS_NAMESERVERS; /* 使用 Zerexa DNS */
    zerexa_response r;
    if (zerexa_domains_register(c, "user@example.com", "hello", "fj.kg", ns, ZEREXA_DNS_NAMESERVER_COUNT,
                                ZEREXA_DEFAULT, &r) == ZEREXA_OK) {
        printf("%s\n", r.body); /* 完整 JSON 响应，用你喜欢的 JSON 库解析 */
    } else {
        fprintf(stderr, "%s: %ld %s %s\n", zerexa_status_string(r.status), r.http_status,
                r.code ? r.code : "", r.message ? r.message : "");
    }
    zerexa_response_free(&r);

    zerexa_client_free(c);
    zerexa_global_cleanup();
    return 0;
}
```

## API

每个函数都会填写 `zerexa_response *out` 并返回 `out->status`。用完调用 `zerexa_response_free`。

| 函数 | 说明 |
| --- | --- |
| `zerexa_quota` | 额度预检 |
| `zerexa_domains_register` / `_list` / `_get` / `_update_nameservers` / `_set_whois_privacy` / `_transfer` / `_delete` | 域名 |
| `zerexa_dns_list` / `_create` / `_update` / `_delete` | 解析记录（`zerexa_dns_record`） |
| `zerexa_hosted_zones_create` / `_list` / `_get` / `_transfer` / `_delete` | 托管任意域名 |
| `zerexa_request` | 尚未封装的接口 |

托管任意域名（`zerexa_hosted_zones_create`）服务端**不做所有权验证**，调用前请自己核实用户拥有该域名。

状态码：`ZEREXA_OK`、`ZEREXA_ERR_INVALID_ARGUMENT`、`ZEREXA_ERR_API`（看 `http_status`、`code`、`message`、`banned`、`retry_after_seconds`）、`ZEREXA_ERR_NETWORK`、`ZEREXA_ERR_TIMEOUT`、`ZEREXA_ERR_NO_MEMORY`。

线程：程序启动时调用一次 `zerexa_global_init()`；之后同一个客户端可以在多个线程里同时使用。重试规则见 [`spec/CLIENT_SPEC.md`](../spec/CLIENT_SPEC.md)。客户端不跟随重定向，`zerexa_client_free` 会先清零内存里的 Token。

## 开发

```bash
cmake -S . -B build && cmake --build build && ctest --test-dir build
# 或
make test
```
