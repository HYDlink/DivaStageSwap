# 部署 DivaStageSwap 到已安装游戏目录，并在 DML 加载列表末尾追加启用。
# 只修改 mods/DivaStageSwap 与 config.toml 的 priority 数组；游戏运行时拒绝部署；已有 settings.ini 保留不覆盖。
param(
  [string]$GameDirectory='E:\SteamLibrary\steamapps\common\Hatsune Miku Project DIVA Mega Mix Plus'
)
$ErrorActionPreference='Stop'
$projectRoot=Split-Path $PSScriptRoot -Parent
Set-Location -LiteralPath $projectRoot
if(Get-Process DivaMegaMix -ErrorAction SilentlyContinue){ throw '游戏正在运行，已停止部署以避免替换已加载的 DLL；未关闭游戏进程。' }

$gameRoot=[IO.Path]::GetFullPath($GameDirectory)
$modsRoot=Join-Path $gameRoot 'mods'
$target=[IO.Path]::GetFullPath((Join-Path $modsRoot 'DivaStageSwap'))
if([IO.Path]::GetDirectoryName($target) -ne [IO.Path]::GetFullPath($modsRoot)){ throw '目标目录校验失败。' }
if(-not (Test-Path -LiteralPath (Join-Path $gameRoot 'DivaMegaMix.exe'))){ throw '指定目录没有 DivaMegaMix.exe。' }

$files=[ordered]@{
  'DivaStageSwap.dll'=(Join-Path $projectRoot 'build/release/DivaStageSwap.dll')
  'config.toml'=(Join-Path $projectRoot 'config/config.toml')
  'settings.ini'=(Join-Path $projectRoot 'config/settings.ini')
  'MmlCpkBridge.dll'=(Join-Path $projectRoot 'third_party/vendor/mml-bridge/MmlCpkBridge.dll')
  'DivaTextureDecoder.dll'=(Join-Path $projectRoot 'third_party/vendor/mml-bridge/DivaTextureDecoder.dll')
  'README.zh-CN.txt'=(Join-Path $projectRoot 'config/README.zh-CN.txt')
  'stage_aliases.toml'=(Join-Path $projectRoot 'config/stage_aliases.toml')
  'THIRD_PARTY_NOTICES.md'=(Join-Path $projectRoot 'THIRD_PARTY_NOTICES.md')
}
foreach($lic in Get-ChildItem -LiteralPath (Join-Path $projectRoot 'third_party/vendor/licenses') -File){
  $files["licenses/$($lic.Name)"]=$lic.FullName
}
# 预置舞台缩略图包（config/thumbnails/*.webp / *.jpg，可为空）。
$thumbDir=Join-Path $projectRoot 'config/thumbnails'
if(Test-Path -LiteralPath $thumbDir){
  foreach($t in Get-ChildItem -LiteralPath $thumbDir -File | Where-Object { $_.Extension -in @('.webp','.jpg','.jpeg') }){ $files["thumbnails/$($t.Name)"]=$t.FullName }
}
foreach($k in $files.Keys){ if(-not (Test-Path -LiteralPath $files[$k])){ throw "缺少部署文件：$k（请先运行 scripts/build.ps1）" } }

$configPath=Join-Path $gameRoot 'config.toml'
$original=[IO.File]::ReadAllText($configPath,[Text.Encoding]::UTF8)
$originalHash=(Get-FileHash -LiteralPath $configPath -Algorithm SHA256).Hash
$matchesFound=[regex]::Matches($original,'(?ms)^priority\s*=\s*\[(?<items>.*?)\]')
if($matchesFound.Count -ne 1){ throw '加载器 priority 数组不是唯一数组，已停止部署。' }
$match=$matchesFound[0]
$items=$match.Groups['items'].Value
$updated=$original
if($items -notmatch '"DivaStageSwap"'){
  $newItems=$items.TrimEnd()
  if($newItems.Trim().Length -gt 0){ $newItems+=', ' }
  $newItems+='"DivaStageSwap"'
  $updated=$original.Substring(0,$match.Index)+'priority = ['+$newItems+']'+$original.Substring($match.Index+$match.Length)
}

$timestamp=Get-Date -Format 'yyyyMMdd-HHmmss'
$backup=Join-Path $projectRoot "artifacts/deployment/$timestamp"
New-Item -ItemType Directory -Force $backup | Out-Null
Copy-Item -LiteralPath $configPath -Destination (Join-Path $backup 'config.toml.before')
[IO.File]::WriteAllText((Join-Path $backup 'config.toml.after'),$updated,[Text.UTF8Encoding]::new($false))

$stage=Join-Path $modsRoot "DivaStageSwap.deploy-$timestamp"
New-Item -ItemType Directory -Path $stage | Out-Null
try{
  foreach($k in $files.Keys){
    $out=Join-Path $stage $k
    New-Item -ItemType Directory -Force (Split-Path $out -Parent) | Out-Null
    Copy-Item -LiteralPath $files[$k] -Destination $out
    if((Get-FileHash -LiteralPath $files[$k]).Hash -ne (Get-FileHash -LiteralPath $out).Hash){ throw "部署文件校验失败：$k" }
  }
  if(Test-Path -LiteralPath $target){
    # 保留玩家已有设置与诊断日志；旧目录整体备份。
    Copy-Item -LiteralPath $target -Destination (Join-Path $backup 'DivaStageSwap.before') -Recurse
    $oldSettings=Join-Path $target 'settings.ini'
    if(Test-Path -LiteralPath $oldSettings){ Copy-Item -LiteralPath $oldSettings -Destination (Join-Path $stage 'settings.ini') -Force }
    # 玩家自己改过的别名表与本地补抓的缩略图也保留。
    $oldAliases=Join-Path $target 'stage_aliases.toml'
    if(Test-Path -LiteralPath $oldAliases){ Copy-Item -LiteralPath $oldAliases -Destination (Join-Path $stage 'stage_aliases.toml') -Force }
    $oldCache=Join-Path $target 'thumbnail_cache'
    if(Test-Path -LiteralPath $oldCache){ Copy-Item -LiteralPath $oldCache -Destination (Join-Path $stage 'thumbnail_cache') -Recurse -Force }
    $oldLog=Join-Path $target 'stage-swap-diagnostics.log'
    if(Test-Path -LiteralPath $oldLog){ Copy-Item -LiteralPath $oldLog -Destination $stage }
  }
  if($updated -ne $original -and (Get-FileHash -LiteralPath $configPath).Hash -ne $originalHash){ throw '加载器配置在部署过程中发生变化，已停止修改。' }
  if(Test-Path -LiteralPath $target){ Remove-Item -LiteralPath $target -Recurse -Force }
  Move-Item -LiteralPath $stage -Destination $target
  if($updated -ne $original){ [IO.File]::WriteAllText($configPath,$updated,[Text.UTF8Encoding]::new($false)) }
  Write-Output "已部署并启用：$target"
  Write-Output "配置备份：$backup"
}catch{
  if(Test-Path -LiteralPath $stage){ Remove-Item -LiteralPath $stage -Recurse -Force }
  if([IO.File]::ReadAllText($configPath) -eq $updated -and $updated -ne $original){
    Copy-Item -LiteralPath (Join-Path $backup 'config.toml.before') -Destination $configPath -Force
  }
  throw
}
