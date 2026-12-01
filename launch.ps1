# RifleX Essentials launcher
#   irm https://github.com/YOUR_GITHUB_USER/RifleXEssentials/releases/latest/download/launch.ps1 | iex
# หรือรันไฟล์นี้ตรง ๆ:  powershell -ExecutionPolicy Bypass -File .\launch.ps1

$ErrorActionPreference = 'Stop'
$Repo = 'YOUR_GITHUB_USER/RifleXEssentials'   # <- แก้เป็น repo ของคุณ

[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
$dir = Join-Path $env:TEMP 'RifleXEssentials'
$exe = Join-Path $dir 'RifleXEssentials.exe'
New-Item -ItemType Directory -Force -Path $dir | Out-Null

Write-Host ''
Write-Host '  RifleX Essentials' -ForegroundColor Cyan
Write-Host '  กำลังดาวน์โหลดเวอร์ชันล่าสุด...' -ForegroundColor DarkGray

$ProgressPreference = 'SilentlyContinue'
Invoke-WebRequest -UseBasicParsing -Uri "https://github.com/$Repo/releases/latest/download/RifleXEssentials.exe" -OutFile $exe
Unblock-File -Path $exe

Write-Host '  เปิดโปรแกรม (Windows จะขอสิทธิ์ผู้ดูแลระบบ)' -ForegroundColor DarkGray
Start-Process -FilePath $exe
