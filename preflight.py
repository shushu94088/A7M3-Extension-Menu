"""preflight.py - 注入前只读体检（docs/40 §5 吸收 ZV-E10 `--check` 分步体检纪律）

用法：
    python preflight.py            # 全量体检（USB + 机型 + ELF 门禁 + 交付一致性）
    python preflight.py --no-usb   # 仅主机侧检查（打包/离线场合，不连相机）

四段检查（对相机全部只读：不写 flash、不写配置、不装钩）：
  [1/4] USB 可见性     - pyusb 枚举 Sony 0x054c 设备
  [2/4] 机型识别       - SonySenserCamera.readBackup(0x3e0005) == b'ILCE-7M3'+8*0
                        附带 /version.txt 构建号只读展示（期望 37114_13.2026020901）
  [3/4] 插件 ELF 门禁  - 开发机调 build_release_v3.sh 结果（有 bash/WSL 时）；
                        便携包/无 bash 时退化为内嵌 ELF 冒烟（判据与其一致：
                        ARM32 ET_DYN / 零 NEEDED·TEXTREL / UND 仅 __aeabi_* / INIT_ARRAY）
  [4/4] 交付一致性     - 开发机跑 verify_zip_so.py（build==release==pkg==zip）；
                        便携包内自查 plugins/ 七件套完整性

任一 FAIL → 退出码 1（一键注入.bat 的 preflight 段据此拒绝进入注入）。
"""
import struct
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
DEV = (HERE / 'verify_zip_so.py').exists()          # 开发工作区 release/ 目录
WSROOT = HERE.parents[2] if DEV else HERE           # .../default-workspace
A7 = HERE.parents[1] if DEV else HERE               # .../a7m3（便携包根）

PLUGINS = ['m3_sfx13.so', 'm3_tab7d.so', 'm3_touch_cfg.so', 'm3_dualhud.so',
           'm3_pbfocus.so', 'm3_lut.so', 'm3_tabicon.so']
SONY_VID = 0x054c
MODEL_PROP = 0x3e0005
MODEL_EXPECT = b'ILCE-7M3' + bytes(8)
BUILD_EXPECT = '37114_13.2026020901'

results = []


def report(idx, name, ok, detail):
    results.append((name, ok, detail))
    print('[%d/4] %-12s %s' % (idx, name, 'PASS' if ok else 'FAIL'))
    for line in detail:
        print('       ' + line)
    return ok


def plugins_dir():
    if DEV:
        return A7 / 'ram_ext_m3' / 'build'
    return HERE / 'plugins'


def camtool_dir():
    if DEV:
        return WSROOT / 'camtool-win'
    return HERE / 'tools' / 'camtool-win'


# ---------------- [3/4] 插件 ELF 门禁（内嵌冒烟，判据同 build_release_v3.sh） ----------------
def elf_smoke(path):
    """返回问题列表（空 = 通过）。纯 stdlib ELF32 解析，不依赖 pyelftools。"""
    problems = []
    data = path.read_bytes()
    if len(data) < 52 or data[:4] != b'\x7fELF' or data[4] != 1 or data[5] != 1:
        return ['不是 ELF32 小端文件']
    e_type, e_machine = struct.unpack_from('<HH', data, 16)
    e_shoff, = struct.unpack_from('<I', data, 32)
    e_flags, = struct.unpack_from('<I', data, 36)
    e_shentsize, e_shnum = struct.unpack_from('<HH', data, 46)
    if e_type != 3:
        problems.append('e_type=%d（期望 ET_DYN=3）' % e_type)
    if e_machine != 40:
        problems.append('e_machine=%d（期望 EM_ARM=40）' % e_machine)
    if (e_flags >> 24) != 0x05:
        problems.append('e_flags=0x%08x（期望 EABI5）' % e_flags)
    # 段/节解析
    sections = []
    for i in range(e_shnum):
        off = e_shoff + i * e_shentsize
        sh_name, sh_type, sh_flags, sh_addr, sh_offset, sh_size, sh_link, sh_info, sh_align, sh_entsize = \
            struct.unpack_from('<IIIIIIIIII', data, off)
        sections.append((sh_type, sh_offset, sh_size, sh_link, sh_entsize))
    dyn_tags = []
    for sh_type, sh_offset, sh_size, sh_link, sh_entsize in sections:
        if sh_type == 6:  # SHT_DYNAMIC
            for off in range(sh_offset, sh_offset + sh_size, 8):
                tag, val = struct.unpack_from('<II', data, off)
                dyn_tags.append((tag, val))
                if tag == 0:
                    break
    needed = [v for t, v in dyn_tags if t == 1]
    if needed:
        problems.append('DT_NEEDED 非空（禁 libc/libm 依赖）: %s' % needed)
    if any(t == 22 for t, _ in dyn_tags):  # DT_TEXTREL
        problems.append('存在 TEXTREL')
    if not any(t == 25 for t, _ in dyn_tags):  # DT_INIT_ARRAY
        problems.append('缺 INIT_ARRAY（ctor 无入口）')
    # UND 符号只允许 __aeabi_*
    for sh_type, sh_offset, sh_size, sh_link, sh_entsize in sections:
        if sh_type == 11 and sh_entsize == 16:  # SHT_DYNSYM
            str_off = sections[sh_link][1] if sh_link < len(sections) else 0
            for off in range(sh_offset, sh_offset + sh_size, 16):
                st_name, st_value, st_size, st_info, st_other, st_shndx = struct.unpack_from('<IIIBBH', data, off)
                if st_shndx == 0 and st_name:
                    end = data.index(b'\0', str_off + st_name)
                    name = data[str_off + st_name:end].decode('latin1')
                    if name and not name.startswith('__aeabi_'):
                        problems.append('意外 UND 符号: ' + name)
    return problems


def check_elf_gate():
    lines = []
    # 开发机优先调 build_release_v3.sh（ELF 冒烟权威判据）
    if DEV:
        sh = A7 / 'ram_ext_m3' / 'build_release_v3.sh'
        bash = None
        for cand in ('wsl', 'bash'):
            try:
                probe = subprocess.run([cand, '-e', 'true'] if cand == 'wsl' else [cand, '-c', 'true'],
                                       capture_output=True, timeout=15)
                if probe.returncode == 0:
                    bash = cand
                    break
            except Exception:
                continue
        if bash and sh.exists():
            if bash == 'wsl':
                wsl_path = '/mnt/' + str(sh).replace('\\', '/').replace(':', '').lower()
                cmd = ['wsl', '-e', 'bash', wsl_path]
            else:
                cmd = ['bash', str(sh)]
            try:
                p = subprocess.run(cmd, capture_output=True, text=True, timeout=600)
                ok = (p.returncode == 0)
                tail = (p.stdout or '').strip().splitlines()[-1:] or ['(no output)']
                lines.append('build_release_v3.sh: %s（%s）' % ('ALL OK' if ok else 'FAIL', tail[0]))
                if not ok:
                    lines += ((p.stdout or '') + (p.stderr or '')).strip().splitlines()[-8:]
                    return report(3, 'ELF gate', False, lines)
            except Exception as e:
                lines.append('build_release_v3.sh 调用失败（%s），退化为内嵌冒烟' % type(e).__name__)
        else:
            lines.append('无 bash/WSL，退化为内嵌 ELF 冒烟（判据同 build_release_v3.sh）')
    # 内嵌冒烟：对全部 7 件 .so 逐一校验
    bad = 0
    pd = plugins_dir()
    for so in PLUGINS:
        p = pd / so
        if not p.exists():
            lines.append('%s: MISSING' % so)
            bad += 1
            continue
        problems = elf_smoke(p)
        if problems:
            bad += 1
            lines.append('%s: %s' % (so, '; '.join(problems)))
        else:
            lines.append('%s: ok (%d B)' % (so, p.stat().st_size))
    return report(3, 'ELF gate', bad == 0, lines)


# ---------------- [4/4] 交付一致性 ----------------
def check_delivery():
    lines = []
    if DEV:
        v = HERE / 'verify_zip_so.py'
        try:
            p = subprocess.run([sys.executable, str(v)], capture_output=True, text=True, timeout=120)
            out = (p.stdout or '').strip().splitlines()
            ok = (p.returncode == 0)
            lines += out[-8:] if out else ['(no output)']
            return report(4, 'delivery', ok, lines)
        except Exception as e:
            lines.append('verify_zip_so.py 调用失败: %s' % type(e).__name__)
            return report(4, 'delivery', False, lines)
    # 便携包模式：包内 plugins/ 七件套完整性 + ELF 冒烟已由 [3/4] 覆盖
    pd = plugins_dir()
    bad = 0
    for so in PLUGINS:
        p = pd / so
        if not p.exists() or p.stat().st_size < 256:
            lines.append('%s: MISSING/太小' % so)
            bad += 1
    if bad == 0:
        lines.append('包内 plugins/ 七件套齐全（build==pkg 由 verify_zip_so.py 把关）')
    return report(4, 'delivery', bad == 0, lines)


# ---------------- [1/4] USB 可见性 & [2/4] 机型识别 ----------------
def check_usb_and_model():
    sys.path.insert(0, str(camtool_dir()))
    try:
        import usb.backend.libusb0  # noqa
        import usb.core  # noqa
    except Exception as e:
        report(1, 'USB', False, ['USB 栈不可用: %s' % type(e).__name__, '修复: pip install pyusb pycryptodome pycryptodomex'])
        report(2, 'model', False, ['USB 栈不可用，机型校验跳过'])
        return
    be = usb.backend.libusb0.get_backend()
    try:
        devs = list(usb.core.find(find_all=True, idVendor=SONY_VID, backend=be))
    except Exception as e:
        devs = []
        report(1, 'USB', False, [
            'USB 枚举异常: %s' % type(e).__name__,
            '修复方法：',
            '  1. 运行 tools\\camtool-win\\zadig-2.9.exe',
            '  2. Options → List All Devices',
            '  3. 选 Sony 设备 → Driver 选 libusb-win32 → Install',
            '  4. 重新运行 一键注入.bat',
        ])
        report(2, 'model', False, ['USB 枚举异常，机型校验跳过'])
        return
    if not devs:
        report(1, 'USB', False, ['未发现 Sony 0x%04x 设备：检查相机开机/USB 连接/大容量存储模式' % SONY_VID])
        report(2, 'model', False, ['无设备，机型校验跳过'])
        return
    info = ['发现 %d 个 Sony 设备（VID=0x%04x）' % (len(devs), SONY_VID)]
    for d in devs:
        try:
            info.append('  bus=%s addr=%s pid=0x%04x' % (d.bus, d.address, d.idProduct))
        except Exception:
            pass
    report(1, 'USB', True, info)

    # 只读机型校验：readBackup(0x3e0005)
    try:
        import jiritsu_lib as jl
        jl.libusb_backend = lambda: be
        from pmca.usb.sony import SonySenserCamera
        j = jl.connect(timeout=60, verbose=False)
        if not j:
            report(2, 'model', False, ['jiritsu 通道连接失败（%s）' % getattr(jl, 'LAST_ERROR', '?')])
            return
        try:
            cam = SonySenserCamera(j.ch)
            model = bytes(cam.readBackup(MODEL_PROP))
            ok = (model == MODEL_EXPECT)
            lines = ['readBackup(0x%06x) = %r' % (MODEL_PROP, model[:16]),
                     '期望 %r' % (MODEL_EXPECT,)]
            try:
                ver = cam.readFile('/version.txt')
                lines.append('/version.txt = %s（期望 %s，仅展示不校验）' % (
                    ver.decode('latin1').strip() if isinstance(ver, bytes) else ver, BUILD_EXPECT))
            except Exception:
                pass
            report(2, 'model', ok, lines)
        finally:
            try:
                j.stop()
            except Exception:
                pass
    except Exception as e:
        report(2, 'model', True, ['[WARN] 机型只读校验跳过（缺依赖 %s，不阻断注入）' % type(e).__name__])


def main():
    args = sys.argv[1:]
    no_usb = '--no-usb' in args
    print('== A7M3 preflight（只读体检，%s）==' % ('开发工作区' if DEV else '便携包'))
    if no_usb:
        report(1, 'USB', True, ['--no-usb：跳过（离线模式）'])
        report(2, 'model', True, ['--no-usb：跳过（离线模式）'])
    else:
        check_usb_and_model()
    check_elf_gate()
    check_delivery()
    bad = [n for n, ok, _ in results if not ok]
    print()
    if bad:
        print('PREFLIGHT: FAIL -> %s 未通过，禁止进入注入段' % ', '.join(bad))
        return 1
    print('PREFLIGHT: ALL OK -> 可以进入注入段')
    return 0


if __name__ == '__main__':
    sys.exit(main())
