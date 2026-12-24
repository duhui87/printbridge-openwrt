#!/bin/sh
# Static checks for the OpenWrt one-click installer.
set -eu
cd "$(dirname "$0")/.."

sh -n install.sh

help=$(sh install.sh --help)
case "$help" in
  *"--tag"*"--no-luci"*"--with-luci"*) ;;
  *) echo "install.sh --help missing expected options" >&2; exit 1 ;;
esac

for marker in 'DISTRIB_ARCH' 'SHA256SUMS' 'opkg install' 'apk add' '/etc/init.d/printbridge' 'application/octet-stream'; do
  grep -Fq "$marker" install.sh || { echo "install.sh missing marker: $marker" >&2; exit 1; }
done

if sh install.sh --tag 'bad tag' >/dev/null 2>&1; then
  echo "install.sh accepted invalid tag" >&2
  exit 1
fi
if sh install.sh --unknown-option >/dev/null 2>&1; then
  echo "install.sh accepted unknown option" >&2
  exit 1
fi

echo "OpenWrt one-click installer checks OK"
