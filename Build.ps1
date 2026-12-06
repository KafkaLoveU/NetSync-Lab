#requires -version 5.1
<#
  一键编译包装：自动处理本机两个已知的工具链问题。

  [问题 1] lib.rsp 里的孤立 /DEF
    UBT 每次重建 makefile 都会把一行只有 "/DEF"、不带文件路径的选项写回
    Intermediate\...\NetSyncLab\UnrealEditor-NetSyncLab.lib.rsp。
    link.exe /LIB 读到它会报 LNK1146 并立即退出，表现为：
      "Link [x64] UnrealEditor-NetSyncLab.lib: Exited with error code 1"
      耗时 0.1~0.2 秒、零错误正文。
    本脚本会先备份整个 rsp（.bak-def-<时间戳>），再删掉那一行，然后重跑。

  [问题 2] 编译阶段的瞬时抽风
    同样的「0.1~0.2 秒、零正文」失败偶尔出现在 Compile 阶段，与 UBA 无关
    （-NoUBA 也一样）。手动跑 cl.exe @obj.rsp 是 EXITCODE=0。
    本脚本对「极短且无错误正文」的失败直接重试一次。

  用法：
    .\Build.ps1                      # 默认 NetSyncLabEditor Win64 Development
    .\Build.ps1 -Config Shipping
    .\Build.ps1 -NoRetry             # 只跑一次，不做任何修复
    .\Build.ps1 -LogOnly             # 只打印结果，不重试（等价 -NoRetry）

  退出码：0 = 成功；1 = 失败（已打印最后 30 行日志）
#>
param(
    [string]$Target   = "NetSyncLabEditor",
    [string]$Platform = "Win64",
    [string]$Config   = "Development",
    [string]$Project  = "D:\UE\NetSync-Lab\NetSyncLab\NetSyncLab.uproject",
    [string]$BuildBat = "D:\UE\UE_5.6\Engine\Build\BatchFiles\Build.bat",
    [switch]$NoRetry
)

$ErrorActionPreference = "Stop"

function Invoke-BuildOnce {
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    $out = & $BuildBat $Target $Platform $Config "-Project=$Project" -WaitMutex
    $sw.Stop()

    $lines = @($out)
    $resultLine = $lines | Where-Object { $_ -match "^\s*Result:" } | Select-Object -Last 1

    $resultText = "(no Result line)"
    if ($resultLine) { $resultText = $resultLine.Trim() }

    $ok = $false
    if ($resultText -match "Succeeded") { $ok = $true }

    $errCount = @($lines | Where-Object { $_ -match "error C|fatal error|LNK1|Error:|error :" }).Count

    $r = @{}
    $r.Seconds = [math]::Round($sw.Elapsed.TotalSeconds, 2)
    $r.Result = $resultText
    $r.Ok = $ok
    $r.ErrCount = $errCount
    $r.Lines = $lines
    return $r
}

function Get-LibRsp {
    $root = Split-Path $Project -Parent
    $buildDir = Join-Path $root "Intermediate\Build"
    if (-not (Test-Path $buildDir)) { return $null }
    return Get-ChildItem -Path $buildDir -Filter "UnrealEditor-*.lib.rsp" -Recurse -ErrorAction SilentlyContinue |
           Sort-Object LastWriteTime -Descending | Select-Object -First 1
}

function Repair-OrphanDef {
    $rsp = Get-LibRsp
    if (-not $rsp) { return $false }

    $lines = Get-Content $rsp.FullName
    $orphan = @($lines | Where-Object { $_.Trim() -eq "/DEF" }).Count
    if ($orphan -eq 0) { return $false }

    $stamp = Get-Date -Format "yyyyMMdd-HHmmss"
    Copy-Item $rsp.FullName "$($rsp.FullName).bak-def-$stamp"
    Set-Content -Path $rsp.FullName -Value ($lines | Where-Object { $_.Trim() -ne "/DEF" }) -Encoding ASCII

    Write-Host "[fix] removed $orphan orphan /DEF line(s) from $($rsp.Name)" -ForegroundColor Yellow
    Write-Host "      backup: $($rsp.Name).bak-def-$stamp" -ForegroundColor DarkGray
    return $true
}

Write-Host "== build $Target $Platform $Config ==" -ForegroundColor Cyan

$r1 = Invoke-BuildOnce
Write-Host ("[1] {0}  ({1}s, errlines={2})" -f $r1.Result, $r1.Seconds, $r1.ErrCount)
if ($r1.Ok) { Write-Host "[ok] build succeeded" -ForegroundColor Green; exit 0 }

if ($NoRetry) {
    $r1.Lines | Select-Object -Last 30
    exit 1
}

$repaired = Repair-OrphanDef

# 既没修 rsp、又跑了 3 秒以上 => 是真实的编译/链接错误，别重试（重试只会浪费一轮）
if ((-not $repaired) -and $r1.Seconds -gt 3) {
    Write-Host "[stop] real failure (took $($r1.Seconds)s, no rsp repair needed) - not retrying" -ForegroundColor Red
    $r1.Lines | Select-Object -Last 30
    exit 1
}

Write-Host "== retry #1 ==" -ForegroundColor Cyan
$r2 = Invoke-BuildOnce
Write-Host ("[2] {0}  ({1}s, errlines={2})" -f $r2.Result, $r2.Seconds, $r2.ErrCount)
if ($r2.Ok) { Write-Host "[ok] build succeeded after 1 retry" -ForegroundColor Green; exit 0 }

# 第二次仍失败：可能是 makefile 重建又把 /DEF 写回来了，再修一次再跑
$again = Repair-OrphanDef
if ($again) {
    Write-Host "== retry #2 ==" -ForegroundColor Cyan
    $r3 = Invoke-BuildOnce
    Write-Host ("[3] {0}  ({1}s, errlines={2})" -f $r3.Result, $r3.Seconds, $r3.ErrCount)
    if ($r3.Ok) { Write-Host "[ok] build succeeded after 2 retries" -ForegroundColor Green; exit 0 }
    $r3.Lines | Select-Object -Last 30
    exit 1
}

$r2.Lines | Select-Object -Last 30
exit 1
