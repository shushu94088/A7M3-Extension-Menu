"""USB 分片上传 v2：编号队列 + 窗口预写（解决 65,535 包序号上限与吞吐）。

协议：
  worker（相机端）按 c_0.bin, c_1.bin ... 顺序追加到 /log/up.bin，每消费一个就把计数写 prog；
  host 维护 8 个块的预写窗口，读一次 prog 补 8 个块。
"""
import argparse
import hashlib
import os
import sys
import time

WS = r'C:\Users\bilib\Documents\deepseek-harness\default-workspace\camtool-win'
os.environ.setdefault('PMCA_ROOT', os.path.join(WS, 'Sony-PMCA-RE-master'))
os.environ.setdefault('CAM_USB_TIMEOUT', '90000')
sys.path.insert(0, WS)

import jiritsu_lib as jl  # noqa: E402

REMOTE = '/tmp/jiritsu'
PAYLOAD = os.path.join(WS, 'libJit_exec.so')
CHUNK = 16384
WINDOW = 8

IMAGES = {
    'official': {
        'local': r'C:\Users\bilib\Downloads\a7m3_work\out\firmware.tar_unpacked\0700_part_image\dev\nflasha15',
        'sha': 'f92837a9fd3819628b8eeb27c1be1af9bc9f338ca9e2053c0c4e45a2aedb322c',
        'bytes': 217267200,
        'dd_count_kb': 212175,
    },
    'prod': {
        'local': r'C:\Users\bilib\Documents\deepseek-harness\default-workspace\a7m3\A7M3-Astra\build_out\usr_prod_a7m3_v1.img',
        'sha': '90d6f2fefb0fc4c3a7e6842361a539638ceddaff3f0dce39a64ccdbae72a58f2',
        'bytes': 314572800,
        'dd_count_kb': 307200,
    },
}

WORKER = b'''#!/bin/sh
exec >/tmp/jiritsu/w.log 2>&1
D=/tmp/jiritsu
OUT=/log/up.bin
rm -f $OUT
i=0
echo 0 > $D/prog
while [ ! -f $D/stop ]; do
  if [ -f $D/c_$i.bin ]; then
    cat $D/c_$i.bin >> $OUT
    rm -f $D/c_$i.bin
    i=$((i+1))
    echo $i > $D/prog
  else
    usleep 10000
  fi
done
/bin/busybox wc -c $OUT > $D/size.txt 2>&1
rm -f $D/stop
echo done > $D/wdone
'''

VERIFY = b'''#!/bin/sh
exec >/tmp/jiritsu/v.log 2>&1
/bin/busybox wc -c /log/up.bin
/bin/busybox sha256sum /log/up.bin
echo "== end =="
'''

FLASH = b'''#!/bin/sh
exec >/tmp/jiritsu/f.log 2>&1
echo "STEP dd start"
dd if=/log/up.bin of=/dev/nflasha15 bs=1M
echo "dd_rc=$?"
sync
echo "STEP verify partition"
dd if=/dev/nflasha15 bs=1024 count=__COUNT__ 2>/dev/null | /bin/busybox sha256sum
echo "STEP flash done"
'''


def wr(j, path, data):
    st, _ = j.jiritsu(15, b'\0' + path.encode() + b'\0')
    if st != 0:
        return ('select', st)
    return ('write', j.jiritsu(16, b'\0\xff\0' + data)[0])


def rd(j, path):
    st, _ = j.jiritsu(15, b'\0' + path.encode() + b'\0')
    if st != 0:
        return st, b''
    return j.jiritsu(17, b'\0\xff\0')


def conn():
    j = jl.connect(timeout=90, verbose=False)
    return j


def read_text(j, path):
    try:
        st, b = rd(j, path)
    except Exception:
        return None
    return b.decode('latin1', errors='replace') if st == 0 and b else ''


def deploy(j, script):
    return wr(j, REMOTE + '/run.sh', script), wr(j, REMOTE + '/libJit.so', open(PAYLOAD, 'rb').read())


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument('--image', choices=['official', 'prod'], required=True)
    ap.add_argument('--flash', action='store_true')
    ap.add_argument('--skip-upload', action='store_true')
    ap.add_argument('--limit', type=int, default=0, help='只上传前 N 个块（测试用）')
    a = ap.parse_args()
    meta = IMAGES[a.image]
    data = open(meta['local'], 'rb').read()
    if a.limit:
        data = data[:a.limit * CHUNK]
    if not a.limit:
        assert len(data) == meta['bytes'], 'size mismatch'
        assert hashlib.sha256(data).hexdigest() == meta['sha'], 'local sha mismatch'
    print('local ok: %d bytes' % len(data))

    if not a.skip_upload:
        j = conn()
        if not j:
            print('connect failed')
            return 1
        print('deploy worker:', deploy(j, WORKER))
        try:
            j.stop()
        except Exception:
            pass
        time.sleep(8)
        j = conn()
        if not j:
            return 2
        print('prog:', read_text(j, REMOTE + '/prog'))

        n = (len(data) + CHUNK - 1) // CHUNK
        written = 0
        acked = -1
        t0 = time.time()
        while acked < n - 1:
            # 填窗口
            while written < n and written < acked + 1 + WINDOW:
                chunk = data[written * CHUNK:(written + 1) * CHUNK]
                try:
                    wr(j, REMOTE + '/c_%d.bin' % written, chunk)
                except Exception as e:
                    print('write failed at %d: %s -> reconnect' % (written, e))
                    try:
                        j.stop()
                    except Exception:
                        pass
                    time.sleep(2)
                    j = conn()
                    if not j:
                        return 3
                    continue
                written += 1
            time.sleep(0.02)
            p = read_text(j, REMOTE + '/prog')
            if p is None:
                print('read prog failed -> reconnect')
                try:
                    j.stop()
                except Exception:
                    pass
                time.sleep(2)
                j = conn()
                if not j:
                    return 4
                continue
            p = p.strip()
            if p.isdigit():
                new_acked = int(p) - 1
                if new_acked < acked:
                    new_acked = acked
                acked = new_acked
            if acked > 0 and acked % 2000 == 0:
                el = time.time() - t0
                print('  acked %d/%d  %.0f KB/s' % (acked, n, acked * CHUNK / 1024 / max(el, 1)))
                if acked % 8000 == 0:
                    print('  reconnect to reset sequence counter')
                    try:
                        j.stop()
                    except Exception:
                        pass
                    time.sleep(2)
                    j = conn()
                    if not j:
                        return 5
        print('upload done: %d chunks in %.1f s' % (n, time.time() - t0))
        wr(j, REMOTE + '/stop', b'')
        time.sleep(3)
        print('size:', read_text(j, REMOTE + '/size.txt'))
        deploy(j, VERIFY)
        try:
            j.stop()
        except Exception:
            pass
        time.sleep(8)
        j = conn()
        if not j:
            return 6
        print('verify:', read_text(j, REMOTE + '/v.log'))
        try:
            j.stop()
        except Exception:
            pass

    if a.flash:
        j = conn()
        if not j:
            return 7
        print('deploy flash:', deploy(j, FLASH.replace(b'__COUNT__', str(meta['dd_count_kb']).encode())))
        try:
            j.stop()
        except Exception:
            pass
        time.sleep(30)
        for _ in range(30):
            j = conn()
            if j:
                txt = read_text(j, REMOTE + '/f.log') or ''
                try:
                    j.stop()
                except Exception:
                    pass
                if 'STEP flash done' in txt:
                    print(txt)
                    return 0
            time.sleep(15)
        print('flash log not complete')
        return 8
    return 0


if __name__ == '__main__':
    sys.exit(main())
