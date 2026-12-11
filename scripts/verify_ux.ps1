$ErrorActionPreference = 'Stop'
param(
    [switch]$SkipReleaseZip,
    [switch]$SkipDeploy
)

$projectRoot = Split-Path -Parent $PSScriptRoot
Push-Location $projectRoot
try {
    Write-Host '[1/4] Release 构建与 CTest 全量验收...'
    pwsh -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1
    ctest --test-dir build\release --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw 'CTest 验收失败。' }

    Write-Host '[2/4] 生成 4K 离屏 UI 预览图...'
    $game = 'E:\SteamLibrary\steamapps\common\Hatsune Miku Project DIVA Mega Mix Plus'
    $homeDir = "$game\mods\DivaStageSwap"
    Start-Process -Wait -NoNewWindow -FilePath build\release\StageSwapPreview.exe -ArgumentList @('--smoke','--size','3840x2160','--game',$game,'--home',$homeDir,'--pv','415','--output','artifacts\preview_balanced_4k.png')
    Start-Process -Wait -NoNewWindow -FilePath build\release\StageSwapPreview.exe -ArgumentList @('--smoke','--size','3840x2160','--game',$game,'--home',$homeDir,'--pv','415','--slot','global.1','--output','artifacts\preview_global_4k.png')
    if (-not (Test-Path artifacts\preview_balanced_4k.png) -or -not (Test-Path artifacts\preview_global_4k.png)) {
        throw '4K 预览图生成失败。'
    }

    if (-not $SkipDeploy) {
        Write-Host '[3/4] 实时检测游戏进程并部署...'
        $proc = Get-Process -Name DivaMegaMix -ErrorAction SilentlyContinue
        if ($proc) {
            Write-Warning "检测到 DivaMegaMix.exe 正在运行 (PID=$($proc.Id))，已按规范跳过部署（不强杀游戏）。"
        } else {
            pwsh -NoProfile -ExecutionPolicy Bypass -File scripts\deploy.ps1
        }
    }

    if (-not $SkipReleaseZip) {
        Write-Host '[4/4] 打包 Release ZIP 并同步到 OneDrive\GeminiDrop...'
        pwsh -NoProfile -ExecutionPolicy Bypass -File scripts\release.ps1
        $drop = 'C:\Users\50886\OneDrive\GeminiDrop'
        New-Item -ItemType Directory -Force -Path $drop | Out-Null
        $zip = Get-ChildItem ..\releases\DivaStageSwap-*.zip | Sort-Object LastWriteTime -Descending | Select-Object -First 1
        if ($zip) { Copy-Item -Force $zip.FullName $drop }
        Copy-Item -Force artifacts\preview_balanced_4k.png, artifacts\preview_global_4k.png $drop
        Write-Host "已同步至：$drop"
    }

    Write-Host 'UX Spec 全链路验收完成。'
} finally {
    Pop-Location
}
