# 打包 DivaStageSwap 本地 Release ZIP，默认输出到上级工作区的 releases/ 目录。
param(
  [string]$Version = '0.2.0',
  [string]$OutDir = ''
)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path $PSScriptRoot -Parent
if (-not $OutDir) {
  $OutDir = Join-Path (Split-Path $projectRoot -Parent) 'releases'
}
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

$files = [ordered]@{
  'DivaStageSwap.dll'      = (Join-Path $projectRoot 'build/release/DivaStageSwap.dll')
  'config.toml'            = (Join-Path $projectRoot 'config/config.toml')
  'settings.ini'           = (Join-Path $projectRoot 'config/settings.ini')
  'MmlCpkBridge.dll'       = (Join-Path $projectRoot 'third_party/vendor/mml-bridge/MmlCpkBridge.dll')
  'DivaTextureDecoder.dll' = (Join-Path $projectRoot 'third_party/vendor/mml-bridge/DivaTextureDecoder.dll')
  'README.zh-CN.txt'       = (Join-Path $projectRoot 'config/README.zh-CN.txt')
  'stage_aliases.toml'     = (Join-Path $projectRoot 'config/stage_aliases.toml')
  'README.md'              = (Join-Path $projectRoot 'README.md')
  'THIRD_PARTY_NOTICES.md' = (Join-Path $projectRoot 'THIRD_PARTY_NOTICES.md')
}
$licDir = Join-Path $projectRoot 'third_party/vendor/licenses'
if (Test-Path -LiteralPath $licDir) {
  foreach ($lic in Get-ChildItem -LiteralPath $licDir -File) {
    $files["licenses/$($lic.Name)"] = $lic.FullName
  }
}
$thumbDir = Join-Path $projectRoot 'config/thumbnails'
if (Test-Path -LiteralPath $thumbDir) {
  foreach ($t in Get-ChildItem -LiteralPath $thumbDir -File | Where-Object { $_.Extension -in @('.webp', '.jpg', '.jpeg') }) {
    $files["thumbnails/$($t.Name)"] = $t.FullName
  }
}
foreach ($k in $files.Keys) {
  if (-not (Test-Path -LiteralPath $files[$k])) {
    throw "缺少发行文件：$k（请先运行 scripts/build.ps1）"
  }
}

$stageRoot = Join-Path $projectRoot 'artifacts/release/.zip-stage'
if (Test-Path -LiteralPath $stageRoot) { Remove-Item -LiteralPath $stageRoot -Recurse -Force }
$modStage = Join-Path $stageRoot 'DivaStageSwap'
New-Item -ItemType Directory -Force -Path $modStage | Out-Null

try {
  foreach ($k in $files.Keys) {
    $out = Join-Path $modStage $k
    New-Item -ItemType Directory -Force -Path (Split-Path $out -Parent) | Out-Null
    Copy-Item -LiteralPath $files[$k] -Destination $out
  }

  $zipName = "DivaStageSwap-v$Version.zip"
  $zipPath = Join-Path $OutDir $zipName
  if (Test-Path -LiteralPath $zipPath) { Remove-Item -LiteralPath $zipPath -Force }
  Compress-Archive -Path $modStage -DestinationPath $zipPath -CompressionLevel Optimal
  Write-Output "已生成 Release ZIP：$zipPath"
} finally {
  if (Test-Path -LiteralPath $stageRoot) { Remove-Item -LiteralPath $stageRoot -Recurse -Force }
}
