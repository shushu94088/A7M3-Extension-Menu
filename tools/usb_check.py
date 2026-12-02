#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""usb_check.py - 相机 USB 连接 / 驱动自检

用法:
  python tools/usb_check.py          # 完整诊断（含 Windows PnP 设备状态）
  python tools/usb_check.py --quick  # 快速判断（Exit 0=找到可注入设备；2=没找到；3=pyusb 缺失）
"""
import subprocess
import sys

SONY_VID = 0x054C
PID_MSC = 0x0C02          # 海量存储器（本工具注入入口，jiritsu_lib.MSC_PID）
PID_MSC_ALT = 0x0D95      # 旧固件/其他机型的大容量存储 PID
PID_SERVICE = 0x0336      # 服务模式（MSC auth 后出现，注入目标）
PID_MTP = 0x0C34          # MTP / WPD 模式（不可注入）
MODE_HINT = {
    0x0C02: '海量存储器 MSC（本工具需要的模式）',
    0x0D95: '大容量存储（旧固件/其他机型）',
    0x0336: '服务模式 Senser（认证后的目标）',
    0x0C34: 'MTP / WPD（请改成海量存储器）',
    0x03E2: '大容量存储（部分机型/主机识别）',
    0x0E0E: '大容量存储（部分机型/主机识别）',
}


def pnp_list():
    try:
        out = subprocess.run(
            ['powershell', '-NoProfile', '-Command',
             "Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match 'VID_054C' } | "
             "Select-Object Status,Class,FriendlyName,InstanceId | Format-Table -AutoSize | Out-String -Width 220"],
            capture_output=True, timeout=60)
        return out.stdout.decode('gbk', 'replace').replace('\r', '')
    except Exception as e:  # noqa: BLE001
        return '(PnP 查询失败: %s)' % e


def main():
    quick = '--quick' in sys.argv
    try:
        import usb.core
        import usb.backend.libusb0
    except Exception as e:  # noqa: BLE001
        print('[X] 缺少 pyusb：%s' % e)
        print('    先按控制台 [1] 安装依赖（pip install pyusb pycryptodome libusb-package）')
        return 3

    backend = usb.backend.libusb0.get_backend()
    if backend is None:
        print('[X] libusb-win32 后端不可用：请先用控制台 [D]（Zadig）安装 libusb-win32 驱动')
        return 2

    try:
        devs = list(usb.core.find(find_all=True, backend=backend))
    except Exception as e:  # noqa: BLE001
        print('[X] USB 枚举失败：%s' % e)
        return 2

    sony = [d for d in devs if d.idVendor == SONY_VID]
    print('libusb 可见设备: %d 个，其中 Sony(054C): %d 个' % (len(devs), len(sony)))
    for d in sony:
        try:
            name = d.product
        except Exception:  # noqa: BLE001
            name = '?'
        print('  - 054C:%04X  bus=%s addr=%s  %s  -> %s' % (
            d.idProduct, d.bus, d.address, name, MODE_HINT.get(d.idProduct, '未知模式')))

    has_msc = any(d.idProduct in (PID_MSC, PID_MSC_ALT) for d in sony)
    has_srv = any(d.idProduct == PID_SERVICE for d in sony)
    print('海量存储器(0x0C02/0x0D95): %s   服务模式(0x0336): %s' % (
        'OK' if has_msc else '缺失', 'OK' if has_srv else '缺失'))

    if not quick:
        print('\n===== Windows PnP（VID_054C）=====')
        print(pnp_list())
        print('===== 判断 =====')
        if has_msc:
            print('[OK] 相机已处于「海量存储器」模式，可以注入。')
        elif has_srv:
            print('[!] 相机停在「服务模式」：拔插 USB 或断电重启，再设为海量存储器。')
        else:
            print('[X] 没有找到 054C:0C02（海量存储器）/ 054C:0D95 / 054C:0336。')
            print('    1. 相机菜单 → 设置 → USB 连接 → **海量存储器（Mass Storage）**（不要 MTP / PC遥控 / 自动）')
            print('    2. 控制台 [D] 用 Zadig 给 Sony 设备装 **libusb-win32**')
            print('    3. 换原装线 / 换 USB 口；关闭 Imaging Edge / PlayMemories / 其他相机软件')
            print('    4. 若 PnP 里有 0x0336 但带感叹号：卸载设备（勾选删除驱动）→ 重插 → Zadig 重装')

    if quick:
        return 0 if (has_msc or has_srv) else 2
    return 0


if __name__ == '__main__':
    sys.exit(main())
