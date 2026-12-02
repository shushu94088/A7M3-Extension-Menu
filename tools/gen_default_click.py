#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""gen_default_click.py - 首次使用时本地生成默认快门点击音（custom_shutter.adf）

不随包分发任何音频样本：用本项目原创合成器生成"咔"声（24000Hz ADF）。
用法: python tools/gen_default_click.py [输出路径]
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import encode_adf


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, '..', 'custom_shutter.adf')
    out = os.path.abspath(out)
    if os.path.isfile(out) and os.path.getsize(out) > 64:
        print('已存在，跳过:', out)
        return 0
    data = encode_adf.click_adf()
    os.makedirs(os.path.dirname(out), exist_ok=True)
    open(out, 'wb').write(data)
    print('已本地合成默认点击音: %s (%d B)' % (out, len(data)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
