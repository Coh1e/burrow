# Windows 快速入门

在 Windows 11 x64 的普通账户下打开系统自带的 Windows PowerShell。以下示例用公开的 v0.4.0 交付包、PowerShell 和系统 tar。只有下载步骤需要联网。示例创建独立的练习目录和进程级 XDG 设置。结束时恢复环境变量，练习文件留在该目录供查看。无需修改用户 PATH。

离线练习时，在联网机器的 [v0.4.0 发布页](https://github.com/Coh1e/burrow/releases/tag/v0.4.0) 下载 ZIP 和 `SHA256SUMS`，传入同一目录，并在练习用的 PowerShell 中设置 `$env:BRW_QUICKSTART_DOWNLOADS` 为该目录的绝对路径。

复制整段到 PowerShell。先观察 CLI 的预览、安装、启动和卸载，再观察父 Blueprint 通过具名参数调用子 Blueprint，锁定同一包并设为默认命令。

```powershell
& {
    $ErrorActionPreference = 'Stop'
    $root = Join-Path $env:LOCALAPPDATA ('brw-quickstart-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
    $catalog = Join-Path $root 'catalog'
    $kit = Join-Path $root 'kit'
    $project = Join-Path $root 'project'
    New-Item -ItemType Directory -Path $root,$catalog,$kit,$project | Out-Null
    Write-Host "练习目录 $root"

    $release = 'https://github.com/Coh1e/burrow/releases/download/v0.4.0'
    $zip = Join-Path $root 'brw-windows-x64.zip'
    $sums = Join-Path $root 'SHA256SUMS'
    if ($env:BRW_QUICKSTART_DOWNLOADS) {
        Copy-Item -LiteralPath (Join-Path $env:BRW_QUICKSTART_DOWNLOADS 'brw-windows-x64.zip') -Destination $zip
        Copy-Item -LiteralPath (Join-Path $env:BRW_QUICKSTART_DOWNLOADS 'SHA256SUMS') -Destination $sums
    } else {
        Invoke-WebRequest -UseBasicParsing "$release/brw-windows-x64.zip" -OutFile $zip
        Invoke-WebRequest -UseBasicParsing "$release/SHA256SUMS" -OutFile $sums
    }
    $match = [regex]::Match((Get-Content -Raw -LiteralPath $sums), '(?m)^([0-9a-fA-F]{64})[ \t]+brw-windows-x64\.zip\r?$')
    if (!$match.Success -or (Get-FileHash -LiteralPath $zip).Hash -ne $match.Groups[1].Value) {
        throw '交付 ZIP 的 SHA-256 校验失败'
    }
    $delivery = Join-Path $root 'delivery'
    Expand-Archive -LiteralPath $zip -DestinationPath $delivery
    $brw = Join-Path $delivery 'brw.exe'

    function Run-Brw {
        & $brw @args
        if ($LASTEXITCODE -ne 0) { throw "brw 退出码 $LASTEXITCODE，命令 $args" }
    }
    function Write-Utf8($path, $value) {
        [IO.File]::WriteAllText($path, $value, [Text.UTF8Encoding]::new($false))
    }
    $paths = @{
        XDG_CONFIG_HOME = 'config'
        XDG_CACHE_HOME = 'cache'
        XDG_DATA_HOME = 'data'
        XDG_STATE_HOME = 'state'
        BRW_BIN_DIR = 'bin'
    }
    $previous = @{}
    try {
        foreach ($name in $paths.Keys) {
            $previous[$name] = [Environment]::GetEnvironmentVariable($name)
            [Environment]::SetEnvironmentVariable($name, (Join-Path $root $paths[$name]))
        }

        # 生成一个只打印问候语的归档包和 UTF-8 本地目录。
        Write-Utf8 (Join-Path $catalog 'hello.cmd') "@echo off`r`necho Hello from Burrow!`r`n"
        & "$env:SystemRoot\System32\tar.exe" -cf (Join-Path $catalog 'hello.tar') -C $catalog hello.cmd
        if ($LASTEXITCODE -ne 0) { throw '系统 tar 创建归档失败' }
        $payloadSha = (Get-FileHash -LiteralPath (Join-Path $catalog 'hello.tar')).Hash.ToLowerInvariant()
        $row = @('hello','1.0','archive','hello.tar',$payloadSha,'hello.cmd') -join "`t"
        $catalogPath = Join-Path $catalog 'catalog.tsv'
        Write-Utf8 $catalogPath "brw-catalog-v1`n$row`n"

        # CLI 生命周期。预览后入口仍不存在。
        Run-Brw source add quickstart $catalogPath --json
        $shim = Join-Path $env:BRW_BIN_DIR 'hello.exe'
        Run-Brw install quickstart/hello --dry-run --json
        if ((Test-Path -LiteralPath $shim) -or (Run-Brw list --json | ConvertFrom-Json).packages.Count -ne 0) {
            throw '预览后出现了安装记录或命令入口'
        }
        Run-Brw install quickstart/hello --json
        & $shim
        if ($LASTEXITCODE -ne 0) { throw 'CLI 安装的命令入口启动失败' }
        Run-Brw uninstall hello --json
        if ((Test-Path -LiteralPath $shim) -or (Run-Brw list --json | ConvertFrom-Json).packages.Count -ne 0) {
            throw '卸载后仍有安装记录或命令入口'
        }

        # Blueprint 父模块传参，子模块使用同一包源并选定命令入口。
        $main = Join-Path $kit 'main.mjs'
        $child = Join-Path $kit 'hello.mjs'
        Write-Utf8 $main 'export default () => [{op:"include",module:"./hello.mjs",args:{name:"hello"}}];'
        Write-Utf8 $child 'export const inputs=["name"]; export default ({name}) => [{op:"tool",registry:"quickstart",name,version:"1.0"},{op:"default",tool:name}];'
        $mainSha = (Get-FileHash -LiteralPath $main).Hash.ToLowerInvariant()
        $childSha = (Get-FileHash -LiteralPath $child).Hash.ToLowerInvariant()
        $manifest = Join-Path $kit 'blueprint.manifest'
        $lines = @('brw-blueprint-v1',"entry`tmain.mjs","platform`twindows","arch`tx86_64",
                   "requires`ttool","requires`tdefault","module`tmain.mjs`t$mainSha","module`thello.mjs`t$childSha")
        Write-Utf8 $manifest (($lines -join "`n") + "`n")
        $manifestSha = (Get-FileHash -LiteralPath $manifest).Hash.ToLowerInvariant()
        $options = @($kit,'--sha256',$manifestSha,'--workspace',$project,'--json')
        Run-Brw blueprint lock @options
        Run-Brw blueprint preview @options
        if (Test-Path -LiteralPath $shim) { throw 'Blueprint 预览创建了命令入口' }
        Run-Brw blueprint apply @options
        & $shim
        if ($LASTEXITCODE -ne 0) { throw 'Blueprint 创建的命令入口启动失败' }
    } finally {
        foreach ($name in $previous.Keys) {
            [Environment]::SetEnvironmentVariable($name, $previous[$name])
        }
    }
}
```

两次启动都应输出 `Hello from Burrow!`。Blueprint 预览和执行的 JSON 中，子步骤的来源应包含 `main.mjs[1] > hello.mjs`。示例生成的清单摘要只用于这次自己生成的本地蓝图。使用他人提供的 Blueprint 时，应从独立可信渠道取得预期摘要。

练习完成后可删除开头打印的练习目录。[原生包源格式](../brw/README.md#register-and-use-a-source) · [Blueprint 组合](../brw/blueprint.md)

## ripgrep

GitHub 发布资产的下载地址可能返回 HTTP 302。Burrow 禁用重定向，安装会在下载步骤停止。预览只列出计划，载荷可用性和摘要在安装时检查。

以 ripgrep 15.2.0 为例，从官方发布页下载 `ripgrep-15.2.0-x86_64-pc-windows-msvc.zip`，放在已解压的 `brw.exe` 旁边。在该目录打开新的 Windows PowerShell 窗口。下面的命令使用官方同名 `.zip.sha256` 文件中的摘要校验 ZIP，并用本地文件名登记包源。[ripgrep 15.2.0 官方发布页](https://github.com/BurntSushi/ripgrep/releases/tag/15.2.0)

```powershell
$ErrorActionPreference = 'Stop'
$base = 'ripgrep-15.2.0-x86_64-pc-windows-msvc'
$zip = "$base.zip"
$sha = '71b2fef860abe467217a538ff31de02f5258807c0129f771846f87bd029aafc5'
if ((Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash -ne $sha) {
    throw 'ripgrep ZIP 的 SHA-256 校验失败'
}

$root = Join-Path $env:LOCALAPPDATA ('brw-ripgrep-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $root | Out-Null
Copy-Item -LiteralPath $zip -Destination (Join-Path $root $zip)
$catalog = Join-Path $root 'catalog.tsv'
$row = @('ripgrep','15.2.0','archive',$zip,$sha,"$base/rg.exe") -join "`t"
[IO.File]::WriteAllText($catalog, "brw-catalog-v1`n$row`n", [Text.UTF8Encoding]::new($false))

$env:XDG_CONFIG_HOME = Join-Path $root 'config'
$env:XDG_CACHE_HOME = Join-Path $root 'cache'
$env:XDG_DATA_HOME = Join-Path $root 'data'
$env:XDG_STATE_HOME = Join-Path $root 'state'
$env:BRW_BIN_DIR = Join-Path $root 'bin'
function Run-Brw {
    & .\brw.exe @args
    if ($LASTEXITCODE -ne 0) { throw "brw 退出码 $LASTEXITCODE，命令 $args" }
}
Run-Brw source add local-tools $catalog
Run-Brw install local-tools/ripgrep --dry-run --json
Run-Brw install local-tools/ripgrep --json
& (Join-Path $env:BRW_BIN_DIR 'ripgrep.exe') --line-number --fixed-strings 'brw-catalog-v1' $catalog
if ($LASTEXITCODE -ne 0) { throw 'ripgrep 搜索失败' }
Run-Brw uninstall ripgrep --json
```

归档内的入口是版本目录下的 `rg.exe`。Burrow 按包名发布 `ripgrep.exe`。搜索应输出 `1:brw-catalog-v1`，卸载应返回 `uninstalled`。练习结束后关闭这个 PowerShell 窗口即可结束本次环境设置。
