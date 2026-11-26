#!/usr/bin/env python3
"""Stage the pinned 26B131 bundle data and kernel ABI used by SimpleBCM."""

import argparse
import gzip
import hashlib
from pathlib import Path

INPUTS = {
    'EAPOLPayload.hpp.gz': (
        '383fde428b6da4e327d493ec2873fdd207e277ba6edcde4d59d68f58666f836f',
        'ItlGoldenGatePayload.inc',
    ),
    'EAPOLKernelABI.hpp.gz': (
        'a4ff87d3ea2e4748c85a6ae1f1a8832285e7b2ac0a93f9d2226676133d651ddf',
        'ItlGoldenGateKernel.inc',
    ),
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('simplebcm', type=Path, help='SimpleBCM fcec84c checkout')
    parser.add_argument('output', type=Path, help='external directory for ITL_GOLDENGATE_COMPONENTS_DIR')
    args = parser.parse_args()
    source = args.simplebcm / 'Resources' / 'GoldenGate'
    prepared = {}
    for filename, (digest, header) in INPUTS.items():
        raw = (source / filename).read_bytes()
        if hashlib.sha256(raw).hexdigest() != digest:
            parser.error(f'{filename} does not match the reviewed SimpleBCM fcec84c data')
        prepared[header] = gzip.decompress(raw)
    prepared['EAP8021X-APPLE_LICENSE'] = (source / 'EAP8021X-APPLE_LICENSE').read_bytes()
    args.output.mkdir(parents=True, exist_ok=True)
    for name, data in prepared.items():
        (args.output / name).write_bytes(data)
    print(args.output.resolve())


if __name__ == '__main__':
    main()
