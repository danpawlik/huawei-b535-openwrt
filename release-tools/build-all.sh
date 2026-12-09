#!/bin/sh
# r3 release: launch image -> engine (pins root + bootstrap sha) -> payload -> offline tests
set -eu
W=/home/boomx/b535-lte-parser/release-r4-20261209; cd $W
ROOT=$(sha256sum openwrt-root.squashfs | cut -c1-64)
BOOT=$(sha256sum src/system/custom/bootstrap.sh | cut -c1-64)
python3 mk-launch.py
python3 mk-engine.py $ROOT $BOOT
python3 mk-payload.py
./venv/bin/python r3-linux.py check >/dev/null && echo "check+validate ok"
python3 test/fake_install.py
