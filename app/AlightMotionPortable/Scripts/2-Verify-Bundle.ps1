#requires -Version 5.1
<#
    Alight Motion Portable - Script 2: Verify Bundle (v0.2)
    -------------------------------------------------------
    در نسخه v0.2 همه اجزا داخل بسته ZIP قرار دارند و نیازی به دانلود نیست.
    این اسکریپت فقط صحت بسته را بررسی می‌کند و در صورت نیاز دیسک مجازی
    اندروید را می‌سازد (کاری که خود EXE هم در اولین Start انجام می‌دهد):

      1) بررسی وجود و سالم بودن QEMU، ISO اندروید، adb و APK
      2) بررسی SHA256 فایل APK با مقدار ثبت‌شده در تحلیل
      3) ساخت Data\Android\system.qcow2 اگر وجود ندارد
      4) نوشتن نام فایل ISO در Config\settings.ini
      5) گزارش کامل در Logs\verify-bundle.txt
#>
[CmdletBinding()]
param([switch]$Yes)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

$Root       = Split-Path -Parent $PSScriptRoot
$LogDir     = Join-Path $Root 'Logs'
$QemuExe    = Join-Path $Root 'Runtime\QEMU\qemu-system-x86_64.exe'
$QemuImg    = Join-Path $Root 'Runtime\QEMU\qemu-img.exe'
$AdbExe     = Join-Path $Root 'Tools\adb.exe'
$ApkPath    = Join-Path $Root 'App\AlightMotion.apk'
$AndroidDir = Join-Path $Root 'Runtime\Android'
$IniPath    = Join-Path $Root 'Config\settings.ini'
$Log        = Join-Path $LogDir 'verify-bundle.txt'

if (-not (Test-Path $LogDir)) { New-Item -ItemType Directory -Path $LogDir -Force | Out-Null }

function Say  { param($m, $c = 'Gray') Write-Host $m -ForegroundColor $c; Add-Content -Path $Log -Value $m -Encoding UTF8 }
function Ok   { param($m) Say ("  [OK]   " + $m) 'Green' }
function Warn { param($m) Say ("  [MISS] " + $m) 'Yellow' }

Set-Content -Path $Log -Value ("Alight Motion Portable - Verify Bundle  |  " + (Get-Date -Format 'yyyy-MM-dd HH:mm:ss')) -Encoding UTF8
Say ("Root: " + $Root)

Say "`n== 1) Bundled components =="
$checks = @(
    @{ p = $QemuExe; n = 'QEMU  (Runtime\QEMU\qemu-system-x86_64.exe)' },
    @{ p = $QemuImg; n = 'qemu-img (Runtime\QEMU\qemu-img.exe)' },
    @{ p = $AdbExe;  n = 'adb    (Tools\adb.exe)' },
    @{ p = $ApkPath; n = 'APK    (App\AlightMotion.apk)' }
)
foreach ($c in $checks) {
    if (Test-Path $c.p) { Ok ("{0}  ({1:N1} MB)" -f $c.n, ((Get-Item $c.p).Length / 1MB)) }
    else                { Warn $c.n }
}

$iso = Get-ChildItem -Path $AndroidDir -Filter *.iso -ErrorAction SilentlyContinue | Select-Object -First 1
if ($iso) { Ok ("ISO    (Runtime\Android\{0})  ({1:N2} GB)" -f $iso.Name, ($iso.Length / 1GB)) }
else      { Warn 'ISO    (Runtime\Android\*.iso)' }

Say "`n== 2) APK SHA256 =="
if (Test-Path $ApkPath) {
    $sha = (Get-FileHash -Path $ApkPath -Algorithm SHA256).Hash.ToLower()
    $expected = 'a902e49e9b4a29c4b455a64d2b1ec0a18fb42032a6e05beb78c7605ef00910f9'
    Say ("  file   : " + $sha)
    Say ("  expect : " + $expected)
    if ($sha -eq $expected) { Ok 'APK hash matches the analyzed build (AMZP_ORIDARK_27NOV)' }
    else { Say '  [DIFF] APK differs from the analyzed build - note its hash in your report' 'Yellow' }
}

Say "`n== 3) Android data disk =="
$diskDir = Join-Path $Root 'Data\Android'
if (-not (Test-Path $diskDir)) { New-Item -ItemType Directory -Path $diskDir -Force | Out-Null }
$disk = Join-Path $diskDir 'system.qcow2'
$diskGB = [int]((Select-String -Path $IniPath -Pattern 'DiskSizeGB=(\d+)').Matches[0].Groups[1].Value)
if (Test-Path $disk) {
    Ok ("system.qcow2 exists ({0:N2} MB apparent)" -f ((Get-Item $disk).Length / 1MB))
} elseif (Test-Path $QemuImg) {
    if ($Yes -or (Read-Host 'Create the virtual Android disk now? [y/n]') -match '^(y|Y)') {
        & $QemuImg create -f qcow2 $disk ("{0}G" -f $diskGB) 2>&1 | Out-Null
        if (Test-Path $disk) { Ok ("system.qcow2 created ({0} GB, sparse)" -f $diskGB) }
        else { Warn 'qemu-img failed - see Logs\qemu-console.log' }
    }
} else {
    Warn 'qemu-img.exe not found - cannot create the disk'
}

Say "`n== 4) settings.ini =="
if ($iso) {
    $cur = (Select-String -Path $IniPath -Pattern '^IsoFile=').Line
    if ($cur -ne ("IsoFile=" + $iso.Name)) {
        (Get-Content $IniPath -Raw) -replace '^IsoFile=.*$', ("IsoFile=" + $iso.Name) |
            Set-Content $IniPath -Encoding ASCII -NoNewline:$false
        Ok ("IsoFile -> " + $iso.Name)
    } else { Ok 'IsoFile already correct' }
}

Say "`n== 5) Windows prerequisites (informational) =="
$os = Get-CimInstance Win32_OperatingSystem
Say ("  OS     : " + $os.Caption + " " + $os.Version)
$ram = (Get-CimInstance Win32_ComputerSystem).TotalPhysicalMemory / 1GB
Say ("  RAM    : {0:N1} GB" -f $ram)
$whpx = (Get-WindowsOptionalFeature -Online -FeatureName HypervisorPlatform -ErrorAction SilentlyContinue)
if ($whpx) {
    Say ("  WHPX   : " + $whpx.State + "  (Enabled = fast WHPX acceleration)")
    if ($whpx.State -ne 'Enabled') {
        Say '  hint   : enable "Windows Hypervisor Platform" in Windows Features for 3-5x speed' 'Yellow'
    }
}

Say "`nDone. Open AlightMotionPortable.exe and press Start." 'Cyan'
