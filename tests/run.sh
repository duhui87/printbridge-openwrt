#!/bin/sh
# Host test suite for the OpenWrt/Linux port.
set -eu
cd "$(dirname "$0")/.."
make -s

mkdir -p /tmp/pb-tests
cc -O2 -Wall -Wextra -Werror -Isrc tests/test_sha256.c src/sha256.c -o /tmp/pb-tests/test_sha256
/tmp/pb-tests/test_sha256

cc -O2 -Wall -Wextra -Icore -Icore/drivers tests/golden.c core/jbig_ar.c -o /tmp/pb-tests/golden
tail -c 89600 tests/pattern.pbm | /tmp/pb-tests/golden > /tmp/pb-tests/out.zjs
cmp /tmp/pb-tests/out.zjs tests/pattern.foo2zjs.zjs
echo "Golden PWG raster bytes OK"

python3 tests/test_mock.py
sh tests/check_install.sh
