# 把游戏目录里本地补抓 / 摄影棚截取的舞台缩略图（mods/DivaStageSwap/thumbnail_cache/*.webp / *.jpg）
# 收进项目的预置缩略图包 config/thumbnails，供 deploy / release 打包。只复制，不删除游戏目录里的文件。
# 用法：pwsh -NoProfile -File scripts/pack_thumbnails.ps1 [-GameDirectory <游戏目录>] [-Overwrite]
param(
  [string]$GameDirectory='E:\SteamLibrary\steamapps\common\Hatsune Miku Project DIVA Mega Mix Plus',
  [switch]$Overwrite
)
$ErrorActionPreference='Stop'
$projectRoot=Split-Path $PSScriptRoot -Parent
$cache=Join-Path $GameDirectory 'mods/DivaStageSwap/thumbnail_cache'
if(-not (Test-Path -LiteralPath $cache)){ throw "没有找到缩略图缓存目录：$cache" }
$out=Join-Path $projectRoot 'config/thumbnails'
New-Item -ItemType Directory -Force -Path $out | Out-Null
$copied=0; $skipped=0
$candidates=Get-ChildItem -LiteralPath $cache -File | Where-Object { $_.Extension -in @('.webp','.jpg','.jpeg') }
# 同一舞台同时有 .webp 和 .jpg 时优先收 .webp
$byStage=@{}
foreach($f in $candidates){
  if($f.Length -lt 64){ $skipped++; continue }   # 残缺文件（纯黑 WebP 约 294B 属正常）
  $key=$f.BaseName.ToUpperInvariant()
  if(-not $byStage.ContainsKey($key) -or ($f.Extension.ToLowerInvariant() -eq '.webp' -and $byStage[$key].Extension.ToLowerInvariant() -ne '.webp')){
    $byStage[$key]=$f
  }
}
foreach($kv in $byStage.GetEnumerator()){
  $f=$kv.Value
  $ext=$f.Extension.ToLowerInvariant()
  $dst=Join-Path $out ($kv.Key+$ext)
  if((Test-Path -LiteralPath $dst) -and -not $Overwrite){ $skipped++; continue }
  Copy-Item -LiteralPath $f.FullName -Destination $dst -Force
  $copied++
}
$allFiles=Get-ChildItem -LiteralPath $out -File | Where-Object { $_.Extension -in @('.webp','.jpg','.jpeg') }
$totalBytes=($allFiles | Measure-Object -Property Length -Sum).Sum
Write-Output ("已收入 {0} 张，跳过 {1} 张；预置包现有 {2} 张（{3:N2} MB）：{4}" -f $copied,$skipped,$allFiles.Count,($totalBytes/1MB),$out)
