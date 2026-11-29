# Burrow

`brw` 是 Burrow 的原生命令行，用 Digby 执行系统操作，用 Blueprint 组合安装和环境配置步骤。

## 安装

Windows 11 x64 原生版的交付文件为 `brw-windows-x64.zip`。从同一发布页面下载 ZIP 和 `SHA256SUMS`，用 `Get-FileHash -Algorithm SHA256 .\brw-windows-x64.zip` 核对摘要。解压后在该目录运行 `./brw.exe list`，并保留随包许可文件。[GitHub Releases](https://github.com/Coh1e/burrow/releases)

首次使用可以从 [Windows 快速入门](docs/windows-quickstart.md) 开始。示例会生成一个本地包源，并用同一个包演示 CLI 和 Blueprint。

## 构建与测试

在 Windows 上将 MinGW-w64 与 CMake 3.25 或更高版本加入 PATH。在仓库根目录打开 Windows PowerShell 5.1，预置固定依赖并构建、测试。

```powershell
./scripts/fetch-deps.ps1
cmake -S . -B .local/native-build -G "MinGW Makefiles"
cmake --build .local/native-build --parallel
ctest --test-dir .local/native-build --output-on-failure
./.local/native-build/brw.exe list
```

## 常用命令

```powershell
brw source add sdk C:\fixtures\catalog.tsv
brw search tool
brw show sdk/tool
brw install sdk/tool --dry-run --json
brw install sdk/tool
brw list
```

## 能力边界

原生首版候选面向 Windows 11 x64。预览按依赖顺序列出操作，实际安装重新读取包源和安装状态，校验载荷后逐包提交。Blueprint 需要可信的清单摘要。Linux 最小版提供文件、文本和 tar 操作。Windows、Linux 和 macOS 共用 Digby 与 Blueprint 行为测试。[三宿主验收记录](brw/README.md#verification-on-native-hosts)

## 文档索引

- [原生包与包源格式](brw/README.md) · [用户环境与注册表](brw/settings.md)
- [Blueprint](brw/blueprint.md) · [Windows devkit](docs/windows-devkit.md)
- [旧 Linux 最小版](brw/minimal.md) · [经 SSH 在 WSL 中离线构建](docs/ssh-build-acceptance.md)

## 许可证

Burrow 采用 MIT 许可证。候选 ZIP 的 `licenses/` 目录包含第三方组件的许可全文。[项目许可](LICENSE) · [第三方来源与许可](THIRD_PARTY.md)
