"""USB 分片上传 v3：数据块 + 提交文件（commit）协议，杜绝半写读取。

协议：
  host  : 依次写 c_<i>.bin（16 KiB），一批写完后写 /tmp/jiritsu/commit（内容为下一块的索引）
  worker: 看到 commit 后，按顺序 cat c_<cur>.bin >> /log/up.bin 并删除，直到 cur == commit，
          然后写 prog，删除 commit
  host  : 等 prog 到达批次末尾，再发下一批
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
BATCH = 32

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
if [ -f $D/worker.pid ]; then
  OLD=$(cat $D/worker.pid)
  [ -n "$OLD" ] && kill -9 $OLD 2>/dev/null
fi
echo $$ > $D/worker.pid
rm -f $OUT $D/commit $D/stop $D/prog
cur=0
echo 0 > $D/prog
while [ ! -f $D/stop ]; do
  if [ -f $D/commit ]; then
    N=$(cat $D/commit)
    while [ $cur -lt $N ]; do
      if [ -f $D/c_$cur.bin ]; then
        cat $D/c_$cur.bin >> $OUT
        rm -f $D/c_$cur.bin
        cur=$((cur+1))
        echo $cur > $D/prog
      else
        break
      fi
    done
    rm -f $D/commit
  else
    usleep 10000
  fi
done
/bin/busybox wc -c $OUT > $D/size.txt 2>&1
rm -f $D/worker.pid
echo done > $D/wdone
'''

VERIFY_SHA = b'''#!/bin/sh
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


def wr(j, path, data, retries=3):
    last = None
    for _ in range(retries):
        try:
            st, _ = j.jiritsu(15, b'\0' + path.encode() + b'\0')
            if st != 0:
                return ('select', st)
            return ('write', j.jiritsu(16, b'\0\xff\0' + data)[0])
        except Exception as e:
            last = e
            time.sleep(0.5)
    raise last


def rd(j, path):
    st, _ = j.jiritsu(15, b'\0' + path.encode() + b'\0')
    if st != 0:
        return st, b''
    return j.jiritsu(17, b'\0\xff\0')


def conn():
    return jl.connect(timeout=90, verbose=False)


def txt(j, path):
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
    ap.add_argument('--limit', type=int, default=0)
    ap.add_argument('--skip-upload', action='store_true')
    ap.add_argument('--resume', action='store_true')
    a = ap.parse_args()
    meta = IMAGES[a.image]
    data = open(meta['local'], 'rb').read()
    if a.limit:
        data = data[:a.limit * CHUNK]
    print('local: %d bytes sha=%s' % (len(data), hashlib.sha256(data).hexdigest()))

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
        print('prog:', txt(j, REMOTE + '/prog'))
        n = (len(data) + CHUNK - 1) // CHUNK
        i = 0
        p0 = txt(j, REMOTE + '/prog')
        if a.resume and p0 and p0.strip().isdigit():
            i = min(int(p0.strip()), n)
            print('resume from chunk', i)
        t0 = time.time()
        while i < n:
            try:
                hi = min(i + BATCH, n)
                for k in range(i, hi):
                    wr(j, REMOTE + '/c_%d.bin' % k, data[k * CHUNK:(k + 1) * CHUNK])
                wr(j, REMOTE + '/commit', str(hi).encode())
                ok = False
                p = None
                for _ in range(600):
                    p = txt(j, REMOTE + '/prog')
                    if p and p.strip().isdigit() and int(p.strip()) >= hi:
                        ok = True
                        break
                    time.sleep(0.01)
                if not ok:
                    raise RuntimeError('batch %d not acked (prog=%r)' % (hi, p))
                i = hi
                if i % 2000 == 0:
                    el = time.time() - t0
                    print('  %d/%d  %.0f KB/s' % (i, n, i * CHUNK / 1024 / max(el, 1)))
                    if i % 8000 == 0:
                        print('  proactive reconnect')
                        try:
                            j.stop()
                        except Exception:
                            pass
                        time.sleep(2)
                        j = conn()
                        if not j:
                            raise RuntimeError('reconnect failed')
            except Exception as e:
                print('error at %d: %s -> reconnect+resume' % (i, e))
                try:
                    j.stop()
                except Exception:
                    pass
                time.sleep(3)
                j = conn()
                if not j:
                    print('reconnect failed hard')
                    return 3
                p = txt(j, REMOTE + '/prog')
                if p and p.strip().isdigit():
                    i = max(i, min(int(p.strip()), n))
                    print('  resumed at', i)
                else:
                    time.sleep(2)
        print('upload done: %d chunks in %.1f s' % (n, time.time() - t0))
        wr(j, REMOTE + '/stop', b'')
        time.sleep(3)
        print('size:', txt(j, REMOTE + '/size.txt'))
        deploy(j, VERIFY_SHA)
        try:
            j.stop()
        except Exception:
            pass
        time.sleep(8)
        j = conn()
        if not j:
            return 4
        print('verify:', txt(j, REMOTE + '/v.log'))
        try:
            j.stop()
        except Exception:
            pass

    if a.flash:
        j = conn()
        if not j:
            return 5
        print('deploy flash:', deploy(j, FLASH.replace(b'__COUNT__', str(meta['dd_count_kb']).encode())))
        try:
            j.stop()
        except Exception:
            pass
        time.sleep(30)
        for _ in range(30):
            j = conn()
            if j:
                t = txt(j, REMOTE + '/f.log') or ''
                try:
                    j.stop()
                except Exception:
                    pass
                if 'STEP flash done' in t:
                    print(t)
                    return 0
            time.sleep(15)
        print('flash log not complete')
        return 6
    return 0


if __name__ == '__main__':
    sys.exit(main())
