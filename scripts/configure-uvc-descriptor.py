#!/usr/bin/env python3
"""Generate a checked private descriptor; never modify managed components."""
import argparse
import hashlib
import json
from pathlib import Path
import re

EXPECTED = {
    'usb_descriptors.h': '48268ff112a8b0ae7d8835d2009778b15c05ac2345f0c65486df53ec2b418bef',
    'usb_descriptors.c': 'eb1cfd98c9f27fde0facd63b3a3b55e7edbb91ad1d6aa67d425f9baa108723a7',
}

def write_changed(path, content):
    if not path.exists() or path.read_bytes() != content:
        path.write_bytes(content)

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--source', required=True, type=Path)
    ap.add_argument('--output', required=True, type=Path)
    args = ap.parse_args()
    metadata = (args.source / 'idf_component.yml').read_text()
    if not re.search(r'^version:\s*[\"\']?1\.3\.1[\"\']?\s*$', metadata, re.M):
        raise SystemExit('Ink Trail descriptor override requires usb_device_uvc 1.3.1')
    data = {}
    for name, expected in EXPECTED.items():
        raw = (args.source / 'tusb' / name).read_bytes()
        if hashlib.sha256(raw).hexdigest() != expected:
            raise SystemExit(f'Unexpected upstream {name}; restore pristine pinned dependencies before building')
        data[name] = raw
    header = data['usb_descriptors.h'].decode()
    begin = header.index('#define TUD_VIDEO_CAPTURE_DESCRIPTOR_MJPEG(')
    end = header.index('#define TUD_VIDEO_CAPTURE_DESCRIPTOR_MULTI_MJPEG(', begin)
    macro = header[begin:end]
    old = '(10000000/_fps), (10000000/_fps), (10000000/_fps)*_fps, (10000000/_fps)'
    new = '(10000000/_fps), (10000000/_fps), (10000000/_fps), (10000000/_fps)'
    if macro.count(old) != 1:
        raise SystemExit('Expected one single-mode MJPEG frame interval tuple')
    data['usb_descriptors.h'] = (header[:begin] + macro.replace(old, new) + header[end:]).encode()
    args.output.mkdir(parents=True, exist_ok=True)
    for name, raw in data.items():
        write_changed(args.output / name, raw)
    provenance = {'component': 'espressif/usb_device_uvc', 'version': '1.3.1',
                  'upstream_sha256': EXPECTED,
                  'generated_sha256': {name: hashlib.sha256(raw).hexdigest() for name, raw in data.items()},
                  'change': 'Single-size MJPEG isochronous descriptor min/max/default interval all equal the configured 8 fps interval',
                  'managed_components_modified': False}
    write_changed(args.output / 'provenance.json', (json.dumps(provenance, indent=2) + '\n').encode())
    print('Ink Trail UVC: private 320x240@8 descriptor configured; managed source unchanged')

if __name__ == '__main__':
    main()
