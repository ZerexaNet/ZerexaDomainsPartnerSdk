# Zerexa Domains Partner SDK

[Zerexa Domains](https://nic.fj.kg) 合作商 API 的官方客户端。合作商用它在自己的服务端为用户注册、管理 Zerexa Domains 域名，以及把任意域名托管到 Zerexa DNS。

接口说明见 [API 文档的「合作商接入」部分](https://nic.fj.kg/api.html#partner)。各语言 SDK 共同遵守的约定见 [`spec/CLIENT_SPEC.md`](spec/CLIENT_SPEC.md)。

> 入站 Token 能注册、转移、删除域名，只能放在你的服务端，绝不能放进网页或 App。

## 语言

| 语言 | 目录 | 状态 | 发布位置 | 标签 |
| --- | --- | --- | --- | --- |
| JavaScript / TypeScript | [`js/`](js/) | 可用（0.1.0） | GitHub Releases；配置后同步 npm | `js-v*` |
| Python | `python/` | 计划中 | GitHub Releases；配置后同步 PyPI | `python-v*` |
| PHP | `php/` | 计划中 | GitHub Releases；Packagist | `php-v*` |
| Go | `go/` | 计划中 | Go 模块（Git 标签即发布） | `go/v*` |
| Rust | `rust/` | 计划中 | GitHub Releases；配置后同步 crates.io | `rust-v*` |
| C | `c/` | 计划中 | GitHub Releases（源码包） | `c-v*` |

JavaScript 版已在 Node.js 18 / 20 / 22、Deno、Bun 和 Cloudflare Workers 上测试。安装与用法见 [`js/README.md`](js/README.md)。

## 发布新版本（以 JavaScript 为例）

1. 修改 `js/package.json` 里的 `version`，如 `0.1.1`。
2. 在 `js/` 目录运行 `npm run build` 和 `npm test`，提交并合并到 `main`。
3. 打标签并推送：

   ```bash
   git tag js-v0.1.1
   git push origin js-v0.1.1
   ```

推送标签后，`.github/workflows/js-release.yml` 会自动：

- 检查标签与 `package.json` 版本一致（不一致直接失败，不会发布）；
- 运行全部测试；
- 创建 GitHub Release，附上 npm 安装包（`.tgz`）、单文件 ESM / CommonJS、类型声明和 SHA-256 校验文件；
- 如果仓库 Secrets 里设置了 `NPM_TOKEN`，同时发布到 npm（带 provenance）。没有设置时跳过这一步，不影响 GitHub Release。

其他语言加入后使用各自的标签前缀，互不影响。

## 许可

Apache-2.0
