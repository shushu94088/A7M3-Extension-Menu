$ErrorActionPreference = 'Continue'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$log = Join-Path $here 'driver_install.log'
function L($s) { Write-Host $s; try { Add-Content -Path $log -Value $s -Encoding UTF8 } catch {} }

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) {
    L '需要管理员权限，正在请求提权...'
    try {
        Start-Process powershell -Verb RunAs -ArgumentList @('-NoProfile','-ExecutionPolicy','Bypass','-File', ('"' + $PSCommandPath + '"'))
    } catch { L '提权失败，请右键 驱动修复.bat -> 以管理员身份运行' }
    exit
}

L '================================================'
L '  A7M3 驱动自动绑定（libusb-win32 for 054C:0C02 / 054C:0336）'
L '================================================'
L ('时间: ' + (Get-Date))

# 1. 导入 libwdi 自签名证书（Root + TrustedPublisher）
$certs = Get-ChildItem (Join-Path $here 'driver\certs\*.cer') -ErrorAction SilentlyContinue
foreach ($c in $certs) {
    L ('导入证书: ' + $c.Name)
    $o1 = certutil -addstore -f Root $c.FullName 2>&1
    $o2 = certutil -addstore -f TrustedPublisher $c.FullName 2>&1
    if ($o1 -match 'Signature OK|already in store') { L '  Root: OK' } else { L ('  Root: ' + ($o1 -join ' ')) }
}

# 2. 安装驱动包（0C02 + 0336）
$infs = @(
    (Join-Path $here 'driver\0C02\ilce-7m3.inf'),
    (Join-Path $here 'driver\0336\sony_usb_device.inf')
)
foreach ($inf in $infs) {
    if (-not (Test-Path $inf)) { L ('[X] 缺少 ' + $inf); continue }
    L ('安装驱动包: ' + (Split-Path -Leaf $inf))
    $out = pnputil /add-driver $inf /install 2>&1
    L ($out -join "`n")
}

# 3. 状态报告
L ''
L '== 当前设备状态 =='
$devs = Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match 'VID_054C&PID_(0C02|0336)' } |
        Select-Object Status, Class, FriendlyName, InstanceId
if ($devs) { L ($devs | Format-Table -AutoSize | Out-String -Width 200) } else { L '（当前没有 0C02/0336 设备；插上相机后 Windows 会自动绑定）' }

$ok = $devs | Where-Object { $_.InstanceId -match 'PID_0C02' -and $_.Status -eq 'OK' -and $_.Class -eq 'libusb-win32 devices' }
if ($ok) {
    L 'DRIVER OK：0x0C02 已绑定 libusb-win32'
} else {
    L 'DRIVER PENDING：0x0C02 还没绑定成功'
    L '  处理：拔插一次 USB 线（让 Windows 重新枚举），或右键"驱动修复.bat"以管理员运行'
    L '  若设备仍在"USB 大容量存储"类下：先拔掉相机 -> 重跑本工具 -> 再插相机'
}
Read-Host '按回车退出' | Out-Null
