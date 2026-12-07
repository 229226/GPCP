# 把 WSL 发行版从 C: 迁到 D:\Software\Linux\Ubuntu-22.04
#
# 用法（PowerShell，普通用户即可）：
#   powershell -ExecutionPolicy Bypass -File <repo>\cgracc\tools\move_wsl_to_d.ps1
#
# 前提：
#   - WSL 版本 >= 2.4（支持 wsl --manage --move）；老版本用 export/import。
#   - 迁移前关闭该发行版里所有进程；脚本会先 wsl --shutdown。
#   - 目标目录必须为空（脚本会创建）。
param(
    [string]$Distro = "Ubuntu-22.04",
    [string]$Target = "D:\Software\Linux\Ubuntu-22.04"
)

$ErrorActionPreference = "Stop"

Write-Host "== 目标: $Target =="
if (Test-Path $Target) {
    $items = Get-ChildItem $Target -Force -ErrorAction SilentlyContinue
    if ($items) { throw "目标目录非空，先清空：$Target" }
} else {
    New-Item -ItemType Directory -Path $Target -Force | Out-Null
}

Write-Host "== 关闭 WSL =="
wsl.exe --shutdown
Start-Sleep -Seconds 2

Write-Host "== 迁移（wsl --manage --move）=="
wsl.exe --manage $Distro --move $Target
if ($LASTEXITCODE -ne 0) {
    throw "wsl --manage --move 失败（WSL 可能低于 2.4）。改用 export/import 方案。"
}

Write-Host "== 校验 =="
wsl.exe -l -v

$key = Get-ChildItem HKCU:\Software\Microsoft\Windows\CurrentVersion\Lxss |
    Where-Object { (Get-ItemProperty $_.PSPath).DistributionName -eq $Distro }
if ($key) {
    $p = Get-ItemProperty $key.PSPath
    Write-Host "BasePath = $($p.BasePath)"
    if ($p.BasePath -ne $Target) {
        Write-Warning "注册表 BasePath 与目标不一致，请检查。"
    }
}
