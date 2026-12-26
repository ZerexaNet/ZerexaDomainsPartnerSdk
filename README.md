# Zerexa Domains Partner SDK

[Zerexa Domains](https://nic.fj.kg) 合作商 API 的官方客户端。合作商用它在自己的服务端为用户注册、管理 Zerexa Domains 域名，以及把任意域名托管到 Zerexa DNS。

接口说明见 [API 文档的「合作商接入」部分](https://nic.fj.kg/api.html#partner)。所有语言遵守同一套约定（方法、错误、重试规则），见 [`spec/CLIENT_SPEC.md`](spec/CLIENT_SPEC.md)。

> 入站 Token 能注册、转移、删除域名，只能放在你的服务端，绝不能放进网页或 App。

## 语言

所有版本都发布在 [GitHub Releases](https://github.com/ZerexaNet/ZerexaDomainsPartnerSdk/releases)，安装不需要任何包仓库账号。

| 语言 | 目录 | 依赖 | 测试平台 | 安装（0.0.1） |
| --- | --- | --- | --- | --- |
| JavaScript / TypeScript | [`js/`](js/) | 无 | Node.js 18/20/22、Deno、Bun、Cloudflare Workers | `npm install https://github.com/ZerexaNet/ZerexaDomainsPartnerSdk/releases/download/js-v0.0.1/zerexa-partner-sdk-0.0.1.tgz` |
| Python | [`python/`](python/) | 无（标准库） | 3.9、3.13；Linux / macOS / Windows | `pip install https://github.com/ZerexaNet/ZerexaDomainsPartnerSdk/releases/download/python-v0.0.1/zerexa_partner_sdk-0.0.1-py3-none-any.whl` |
| PHP | [`php/`](php/) | 无（有 ext-curl 时使用） | 8.1–8.4；Linux / macOS / Windows | Composer 配置见 [`php/README.md`](php/README.md) |
| Go | [`go/`](go/) | 无（标准库） | 1.21、最新版；Linux / macOS / Windows | `go get github.com/ZerexaNet/ZerexaDomainsPartnerSdk/go@v0.0.1` |
| Rust | [`rust/`](rust/) | ureq、serde_json | 1.85、最新版；Linux / macOS / Windows | `zerexa-partner-sdk = { git = "https://github.com/ZerexaNet/ZerexaDomainsPartnerSdk", tag = "rust-v0.0.1" }` |
| C | [`c/`](c/) | libcurl | Linux（gcc、clang）、macOS | 源码包 + CMake，见 [`c/README.md`](c/README.md) |

每种语言都有一个最基本的用法示例和完整方法表，见各自目录的 README。

## 发布新版本

每种语言的版本号和标签独立：

| 语言 | 版本号位置 | 标签 |
| --- | --- | --- |
| JavaScript | `js/package.json` 和 `js/src/index.js` 的 `VERSION`（改后运行 `npm run build`） | `js-v<版本>` |
| Python | `python/pyproject.toml` 和 `_client.py` 的 `VERSION` | `python-v<版本>` |
| PHP | `php/src/Client.php` 的 `VERSION` | `php-v<版本>` |
| Go | `go/client.go` 的 `Version` | `go/v<版本>` |
| Rust | `rust/Cargo.toml` | `rust-v<版本>` |
| C | `c/include/zerexa_partner.h` 和 `c/CMakeLists.txt` | `c-v<版本>` |

改好版本号并合并到 `main` 后，推送标签即可，例如：

```bash
git tag python-v0.0.2
git push origin python-v0.0.2
```

推送标签后，对应的 `.github/workflows/<语言>-release.yml` 会自动检查标签与代码里的版本号一致（不一致直接失败、不发布），运行全部测试，然后创建 GitHub Release 并附上安装包和 SHA-256 校验文件。可以一次推送多个标签，同时发布多种语言。

可选：在仓库 Secrets 里设置 `NPM_TOKEN`、`PYPI_API_TOKEN` 或 `CARGO_REGISTRY_TOKEN` 后，同一流程会顺带发布到 npm、PyPI 或 crates.io；没有设置时只跳过这一步，GitHub Release 照常发布。Go 模块由标签本身发布，流程会通知 Go 模块代理立即收录。

## 许可

Apache-2.0
