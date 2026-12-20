#requires -Version 5.1
<#
    Alight Motion Portable - Script 0: Collect Debug Package (v0.3)
    ---------------------------------------------------------------
    وقتی چیزی درست کار نمی‌کند، این اسکریپت را اجرا کنید:
        PowerShell:  Scripts\0-Collect-Debug.ps1
        یا دوبار کلیک روی  Collect-Debug.bat  کنار EXE

    کارهایی که می‌کند:
      1) بررسی سخت‌افزار را اجرا می‌کند (اگر قبلاً اجرا نشده)
      2) همه لاگ‌های Logs را جمع می‌کند (launcher.log, qemu-console.log,
         Guest-Serial.log, verify-bundle.txt, Install-APK.txt, ...)
      3) وضعیت WHPX / VT-x / RAM / دیسک را یک‌جا خلاصه می‌کند
      4) تنظیمات فعلی Config\settings.ini را ضمیمه می‌کند
      5) همه را در  Logs\Debug-Package-YYYYMMDD-HHMM.zip  می‌ریزد

    همین فایل ZIP را برای من بفرستید تا مشکل را دقیق تشخیص دهم.
#>

[CmdletBinding()]
param()

$ErrorActionPreference = 'Continue'
$ProgressPreference   = 'SilentlyContinue'

$Root   = Split-Path -Parent $PSScriptRoot
$LogDir = Join-Path $Root 'Logs'
if (-not (Test-Path $LogDir)) { New-Item -ItemType Directory -Path $LogDir -Force | Out-Null }

$Stamp = Get-Date -Format 'yyyyMMdd-HHmm'
$OutZip  = Join-Path $LogDir ("Debug-Package-{0}.zip" -f $Stamp)
$Stage   = Join-Path $env:TEMP ("amp-debug-" + $Stamp)
if (Test-Path $Stage) { Remove-Item $Stage -Recurse -Force }
New-Item -ItemType Directory -Path $Stage | Out-Null

Write-Host '=== Alight Motion Portable - Debug Package ===' -ForegroundColor Cyan

function Add-Summary {
    $s = Join-Path $Stage 'summary.txt'
    $L = @()
    $L += "Alight Motion Portable - debug summary"
    $L += "collected : $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')"
    $L += ""
    $L += "[OS]"
    $L += (Get-CimInstance Win32_OperatingSystem | Select-Object Caption, Version, BuildNumber, OSArchitecture, TotalVisibleMemorySize, FreePhysicalMemory | Format-List | Out-String)
    $L += "[CPU]"
    $L += (Get-CimInstance Win32_Processor | Select-Object Name, NumberOfCores, NumberOfLogicalProcessors, VirtualizationFirmwareEnabled | Format-List | Out-String)
    $L += "[RAM modules]"
    $L += (Get-CimInstance Win32_PhysicalMemory | Select-Object Capacity, Speed | Format-Table | Out-String)
    $L += "[GPU]"
    $L += (Get-CimInstance Win32_VideoController | Select-Object Name, DriverVersion, AdapterRAM | Format-List | Out-String)
    $L += "[WHPX / Hyper-V status]"
    try {
        $f = Get-WindowsOptionalFeature -Online -FeatureName HypervisorPlatform -ErrorAction Stop
        $L += "HypervisorPlatform : $($f.State)"
    } catch { $L += "HypervisorPlatform : cannot query ($($_.Exception.Message))" }
    try {
        $s2 = systeminfo.exe 2>$null | Select-String -Pattern 'Hyper-V|Virtualization'
        $L += ($s2 | Out-String)
    } catch { }
    $L += "[Disks]"
    $L += (Get-CimInstance Win32_DiskDrive | Select-Object Model, Size | Format-Table | Out-String)
    $L += "[Bundle files]"
    foreach ($p in @('Runtime\QEMU\qemu-system-x86_64.exe','Runtime\QEMU\qemu-img.exe',
                     'Runtime\Android\android-x86-9.0-r2-houdini.iso','Runtime\Android\kernel',
                     'Runtime\Android\initrd.img','Tools\adb.exe','App\AlightMotion.apk',
                     'Data\Android\system.qcow2','AlightMotionPortable.exe')) {
        $full = Join-Path $Root $p
        if (Test-Path $full) {
            $len = (Get-Item $full).Length
            $L += ("OK    {0}  ({1:N0} bytes)" -f $p, $len)
        } else {
            $L += ("MISS  {0}" -f $p)
        }
    }
    $L += ""
    $L += "[QEMU running?]"
    $q = Get-Process -Name qemu-system-x86_64 -ErrorAction SilentlyContinue
    if ($q) { $L += "qemu-system-x86_64 running, PID $($q.Id -join ', ')" } else { $L += "not running" }
    $L | Set-Content -Path $s -Encoding UTF8
}

# 1) hardware report (script 1) if missing
$hw = Join-Path $LogDir 'HardwareReport.txt'
if (-not (Test-Path $hw)) {
    $s1 = Join-Path $PSScriptRoot '1-Inspect-Hardware.ps1'
    if (Test-Path $s1) {
        Write-Host '  running hardware inspection (1-2 minutes)...'
        try { & $s1 *> $null } catch { }
    }
}

# 2) copy all logs
Write-Host '  copying logs...'
Get-ChildItem -Path $LogDir -File -ErrorAction SilentlyContinue |
    Where-Object { $_.Name -notlike 'Debug-Package-*' } |
    ForEach-Object { Copy-Item $_.FullName -Destination $Stage -Force }

# 3) config + bundle state
Add-Summary
Copy-Item (Join-Path $Root 'Config\settings.ini') -Destination $Stage -Force -ErrorAction SilentlyContinue

# 4) zip it
Write-Host '  compressing...'
if (Test-Path $OutZip) { Remove-Item $OutZip -Force }
Compress-Archive -Path (Join-Path $Stage '*') -DestinationPath $OutZip -Force
Remove-Item $Stage -Recurse -Force

$size = (Get-Item $OutZip).Length / 1KB
Write-Host ''
Write-Host ("DONE -> {0}  ({1:N0} KB)" -f $OutZip, $size) -ForegroundColor Green
Write-Host 'همین فایل ZIP را برای من بفرستید (پیوست چت).'
