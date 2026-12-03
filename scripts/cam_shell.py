"""cam_shell.py - 在相机上执行一段 shell（经 Jiritsu run.sh 通道）v1.49

用法: python cam_shell.py <script文件路径 或 直接的 shell 命令串>
输出打印到 stdout，结尾追加唯一 RID 哨兵（只认本次运行，杜绝陈旧输出）。

v1.49 修复「执行通道」三类硬伤：
  1. 陈旧 out_plugin.txt：删除失败时轮询会命中上次的 "== done =="
     → 每次运行生成唯一 RID，只接受包含本次 RID 的输出
  2. dlopen 缓存：重复写同尺寸 libJit.so 不会重新执行载荷
     → 重试时对载荷做不同长度 padding
  3. 挂载/写入失败被忽略
     → 写探针判挂载 + 检查 run.sh 写入 resp，失败自动 MOUNT 重试
"""
import os
import sys
import time
import binascii

WS = os.environ.get('CAMTOOL', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools', 'camtool-win'))
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '60000')
sys.path.insert(0, WS)

import usb.backend.libusb0  # noqa: E402
import jiritsu_lib as jl  # noqa: E402

REMOTE = '/tmp/jiritsu'
R_RUN = REMOTE + '/run.sh'
R_LIB = REMOTE + '/libJit.so'
OUT = REMOTE + '/out_plugin.txt'
PAYLOAD = os.path.join(WS, 'payload', 'libJit_exec.so')


def _select(j, path):
    st, _ = j.jiritsu(15, b'\0' + path.encode() + b'\0')
    return st


def write_file(j, path, data):
    st = _select(j, path)
    if st != 0:
        return ('select', st)
    return ('write', j.jiritsu(16, b'\0\xff\0' + data)[0])


def read_file(j, path):
    st = _select(j, path)
    if st != 0:
        return st, b''
    return j.jiritsu(17, b'\0\xff\0')


def mnt_write_probe(j):
    """写探针：判断 /tmp/jiritsu 是否可写（比文件存在性可靠）。"""
    try:
        st, _ = j.jiritsu(15, b'\0' + (REMOTE + '/.camshell_mnt').encode() + b'\0')
        if st != 0:
            return False
        if j.jiritsu(16, b'\0\xff\0' + b'ok')[0] != 0:
            return False
        try:
            j.delete_file(REMOTE + '/.camshell_mnt')
        except Exception:
            pass
        return True
    except Exception:
        return False


def ensure_mount(j, tries=3):
    for i in range(1, tries + 1):
        if mnt_write_probe(j):
            return True
        try:
            st, _ = j.jiritsu(0x4002)
        except Exception:
            st = 'exc'
        time.sleep(0.6)
        if mnt_write_probe(j):
            print('（已自动重新挂载 /tmp/jiritsu）')
            return True
        print('（/tmp/jiritsu 不可写，MOUNT=%s，重试 %d/%d）' % (
            ('0x%08x' % st) if isinstance(st, int) else st, i, tries))
        time.sleep(1.0)
    return False


def _robust_connect(jl):
    import time as _t
    for i in (1, 2, 3):
        try:
            j = jl.connect_hardened(attempts=3, timeout=60, verbose=True)
        except Exception as e:
            print('connect attention %d: %s' % (i, type(e).__name__))
            j = None
        if j:
            return j
        print('connect retry %d...' % i)
        _t.sleep(4)
    return None


def _run_once(j, cmd_body, rid, pad):
    """执行一次；返回输出文本或 None。"""
    sentinel = ('== done ==' + rid).encode()
    try:
        j.delete_file(OUT)
    except Exception:
        pass
    cmd = ('#!/bin/sh\nexec > ' + OUT + ' 2>&1\n' + cmd_body +
           '\necho "' + '== done ==' + rid + '"\n')
    if not ensure_mount(j):
        return None
    resp = write_file(j, R_RUN, cmd.encode())
    if resp[0] != 'write' or resp[1] != 0:
        print('run.sh 写入失败:', resp)
        if not ensure_mount(j):
            return None
        resp = write_file(j, R_RUN, cmd.encode())
        if resp[0] != 'write' or resp[1] != 0:
            print('run.sh 写入仍失败:', resp)
            return None
    try:
        blob = open(PAYLOAD, 'rb').read() + b'\x00' * pad
    except Exception as e:
        print('载荷读取失败:', e)
        return None
    resp = write_file(j, R_LIB, blob)
    if resp[0] != 'write' or resp[1] != 0:
        print('libJit 写入失败:', resp)
        return None

    t0 = time.time()
    while time.time() - t0 < 45:
        try:
            st, data = read_file(j, OUT)
        except Exception:
            data = b''
        if data and sentinel in data:
            text = data.decode('utf-8', 'replace')
            idx = text.find('== done ==' + rid)
            return text[:idx]
        time.sleep(0.8)
    return None


def main():
    if len(sys.argv) < 2:
        print('usage: cam_shell.py <script-file | shell command>')
        return 1
    arg = sys.argv[1]
    if os.path.isfile(arg):
        body = open(arg, 'r', encoding='utf-8').read()
    else:
        body = arg

    rid = binascii.hexlify(os.urandom(4)).decode()
    last = None
    for attempt, pad in enumerate((0, 4, 8), 1):
        j = _robust_connect(jl)
        if not j:
            print('connect failed')
            return 1
        try:
            print('mount:', j.jiritsu(0x4002))
            time.sleep(0.6)
            out = _run_once(j, body, rid, pad)
        finally:
            try:
                j.stop()
            except Exception:
                pass
        if out is not None:
            print(out[:16000].rstrip('\n'))
            print('== done ==')
            return 0
        print('（第 %d 次执行无响应：载荷缓存/通道抖动，换尺寸重试）' % attempt)
        last = attempt
    print('(no output) 执行通道 %d 次重试均失败；请检查 /tmp/jiritsu 是否只读，或拔电池重启' % (last or 0))
    return 1


if __name__ == '__main__':
    sys.exit(main())
