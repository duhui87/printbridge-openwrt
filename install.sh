#!/bin/sh
# One-click PrintBridge installer/updater for OpenWrt / ImmortalWrt routers.
# Downloads the matching package from GitHub Releases, verifies SHA-256 and
# installs it with opkg (or apk on newer OpenWrt releases).
set -eu

REPO="${PB_REPO:-duhui87/printbridge-openwrt}"
TAG=""
LUCI_MODE="auto"
PROG="printbridge-install"

log() { printf '[%s] %s\n' "$PROG" "$*"; }
warn() { printf '[%s] 警告：%s\n' "$PROG" "$*" >&2; }
die() { printf '[%s] 错误：%s\n' "$PROG" "$*" >&2; exit 1; }

usage() {
  cat <<'EOF'
用法：sh install.sh [选项]

从 GitHub Releases 下载、校验并安装/升级 PrintBridge（仅支持 OpenWrt / ImmortalWrt）。

选项：
  --tag TAG       安装指定 Release 标签（默认使用最新 Release，例如 v2.4.2-r14-15）
  --no-luci       不安装 LuCI 菜单入口
  --with-luci     必须安装 LuCI 菜单入口（缺少包时失败）
  -h, --help      显示本帮助

环境变量：
  PB_REPO=owner/repo  覆盖 GitHub 仓库（默认 duhui87/printbridge-openwrt）
EOF
}

while [ $# -gt 0 ]; do
  case "$1" in
    --tag)
      [ $# -ge 2 ] || die "--tag 需要一个参数"
      TAG=$2
      [ -n "$TAG" ] || die "--tag 不能为空"
      shift 2
      ;;
    --tag=*)
      TAG=${1#*=}
      [ -n "$TAG" ] || die "--tag 不能为空"
      shift
      ;;
    --no-luci)
      LUCI_MODE=no
      shift
      ;;
    --with-luci)
      LUCI_MODE=yes
      shift
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      usage >&2
      die "未知参数：$1"
      ;;
  esac
done

if [ -n "$TAG" ]; then
  case "$TAG" in
    *[!A-Za-z0-9._-]*) die "无效的 Release 标签：$TAG" ;;
  esac
fi

[ "$(id -u)" -eq 0 ] || die "请以 root 运行（例如：ssh root@路由器IP）"
if [ ! -f /etc/openwrt_release ] && [ ! -x /sbin/uci ] && [ ! -x /usr/bin/ubus ]; then
  die "该脚本只能在 OpenWrt / ImmortalWrt 路由器上运行"
fi

if command -v opkg >/dev/null 2>&1; then
  PKG_MGR=opkg
  PKG_EXT=ipk
elif command -v apk >/dev/null 2>&1; then
  PKG_MGR=apk
  PKG_EXT=apk
else
  die "未找到 opkg 或 apk 包管理器，无法安装"
fi

detect_arch() {
  arch=""
  if [ -f /etc/openwrt_release ]; then
    arch=$(sed -n 's/^DISTRIB_ARCH=//p' /etc/openwrt_release | head -n1 | tr -d "'\"")
  fi
  if [ -z "$arch" ] && [ "$PKG_MGR" = opkg ]; then
    arch=$(opkg print-architecture 2>/dev/null | awk '$1=="arch" && $2!="all" && $2!="noarch" {print $2; exit}')
  fi
  if [ -z "$arch" ] && command -v apk >/dev/null 2>&1; then
    arch=$(apk --print-arch 2>/dev/null | head -n1)
  fi
  [ -n "$arch" ] || die "无法检测目标架构（/etc/openwrt_release 缺少 DISTRIB_ARCH）"
  printf '%s\n' "$arch"
}

ARCH=$(detect_arch)
log "检测到架构：$ARCH，包管理器：$PKG_MGR"

TMP=$(mktemp -d /tmp/printbridge-install.XXXXXX 2>/dev/null || true)
if [ -z "$TMP" ]; then
  TMP="/tmp/printbridge-install.$$"
  mkdir -p "$TMP" || die "无法创建临时目录"
fi
cleanup() { [ -n "${TMP:-}" ] && rm -rf "$TMP"; }
trap cleanup 0
trap 'exit 130' INT TERM HUP

run_download() {
  tool=$1
  url=$2
  out=$3
  case "$tool" in
    curl) curl -fsSL --connect-timeout 15 --retry 2 -o "$out" "$url" ;;
    wget) wget -q -T 20 -O "$out" "$url" ;;
    uclient-fetch) uclient-fetch -O "$out" "$url" ;;
    *) return 1 ;;
  esac
}

download_file() {
  url=$1
  out=$2
  if [ -n "${PB_DL_TOOL:-}" ]; then
    run_download "$PB_DL_TOOL" "$url" "$out"
    return $?
  fi
  for tool in curl wget uclient-fetch; do
    if command -v "$tool" >/dev/null 2>&1; then
      if run_download "$tool" "$url" "$out"; then
        PB_DL_TOOL=$tool
        return 0
      fi
      rm -f "$out"
    fi
  done
  return 1
}

have_downloader() {
  command -v curl >/dev/null 2>&1 || \
    command -v wget >/dev/null 2>&1 || \
    command -v uclient-fetch >/dev/null 2>&1
}

if ! have_downloader; then
  log "未找到下载工具，尝试通过 $PKG_MGR 安装..."
  if [ "$PKG_MGR" = opkg ]; then
    opkg update >/dev/null 2>&1 || true
    opkg install ca-bundle uclient-fetch libustream-mbedtls >/dev/null 2>&1 || \
      opkg install ca-bundle wget-ssl >/dev/null 2>&1 || \
      opkg install ca-bundle curl >/dev/null 2>&1 || true
  else
    apk update >/dev/null 2>&1 || true
    apk add ca-bundle uclient-fetch libustream-mbedtls >/dev/null 2>&1 || \
      apk add ca-bundle curl >/dev/null 2>&1 || true
  fi
  have_downloader || die "缺少 HTTPS 下载工具，请先安装 ca-bundle 和 uclient-fetch/libustream-mbedtls（或 curl / wget-ssl）"
fi

if [ -n "$TAG" ]; then
  API_URL="https://api.github.com/repos/$REPO/releases/tags/$TAG"
else
  API_URL="https://api.github.com/repos/$REPO/releases/latest"
fi

log "获取 Release 信息..."
download_file "$API_URL" "$TMP/release.json" || \
  die "下载 Release 信息失败。请检查网络、DNS 与证书包，并确认已安装 ca-bundle 及 libustream-mbedtls（或使用 curl / wget-ssl）"

COMPACT=$(tr -d ' \t\r\n' < "$TMP/release.json")
if [ -z "$TAG" ]; then
  TAG=$(printf '%s' "$COMPACT" | tr ',' '\n' | \
    sed -n 's/.*"tag_name":"\([^"]*\)".*/\1/p' | head -n1)
  [ -n "$TAG" ] || die "无法解析 Release 标签（可能触发 GitHub API 限流，请稍后重试）"
fi
log "目标 Release：$TAG"

API_ASSET_URLS=$(printf '%s' "$COMPACT" | tr ',' '\n' | \
  sed -n 's/.*"url":"\([^"]*\/releases\/assets\/[0-9][0-9]*\)".*/\1/p')
BROWSER_URLS=$(printf '%s' "$COMPACT" | tr ',' '\n' | \
  sed -n 's/.*"browser_download_url":"\([^"]*\)".*/\1/p')
[ -n "$BROWSER_URLS" ] || die "Release $TAG 没有可下载的附件（请确认标签是否正确）"
printf '%s\n' "$API_ASSET_URLS" > "$TMP/api_urls"

MAIN_URL=""
MAIN_API_URL=""
MAIN_NAME=""
LUCI_URL=""
LUCI_API_URL=""
LUCI_NAME=""
SUM_URL=""
SUM_API_URL=""
asset_index=0
while IFS= read -r burl; do
  [ -n "$burl" ] || continue
  asset_index=$((asset_index + 1))
  name=${burl##*/}
  aurl=$(sed -n "${asset_index}p" "$TMP/api_urls")
  case "$name" in
    printbridge_*_"$ARCH.$PKG_EXT")
      MAIN_URL=$burl
      MAIN_API_URL=$aurl
      MAIN_NAME=$name
      ;;
    luci-app-printbridge_*_all."$PKG_EXT")
      LUCI_URL=$burl
      LUCI_API_URL=$aurl
      LUCI_NAME=$name
      ;;
    SHA256SUMS)
      SUM_URL=$burl
      SUM_API_URL=$aurl
      ;;
  esac
done <<EOF
$BROWSER_URLS
EOF

[ -n "$MAIN_URL" ] || \
  die "Release $TAG 中没有适用于 $ARCH/$PKG_MGR 的主程序包（需要 printbridge_*_${ARCH}.${PKG_EXT}）"
[ -n "$SUM_URL" ] || die "Release $TAG 缺少 SHA256SUMS，无法校验安装包"

# When github.com is unreachable but api.github.com works, fall back to the
# API asset endpoint with "Accept: application/octet-stream" via curl.
USE_API_ASSET=0
CURL_TRIED=0

ensure_curl() {
  command -v curl >/dev/null 2>&1 && return 0
  [ "$CURL_TRIED" = 1 ] && return 1
  CURL_TRIED=1
  log "直接下载失败，尝试通过 $PKG_MGR 安装 curl 作为备用下载工具..."
  if [ "$PKG_MGR" = opkg ]; then
    opkg update >/dev/null 2>&1 || true
    opkg install ca-bundle curl >/dev/null 2>&1 || true
  else
    apk update >/dev/null 2>&1 || true
    apk add ca-bundle curl >/dev/null 2>&1 || true
  fi
  command -v curl >/dev/null 2>&1
}

download_asset() {
  burl=$1
  aurl=$2
  out=$3
  if [ "$USE_API_ASSET" = 0 ]; then
    if download_file "$burl" "$out"; then
      return 0
    fi
    rm -f "$out"
    USE_API_ASSET=1
  fi
  [ -n "$aurl" ] || return 1
  ensure_curl || return 1
  if curl --http1.1 -fsSL --connect-timeout 15 --retry 2 \
      -H 'Accept: application/octet-stream' -o "$out" "$aurl"; then
    PB_DL_TOOL=curl
    return 0
  fi
  rm -f "$out"
  return 1
}

WANT_LUCI=0
case "$LUCI_MODE" in
  yes)
    WANT_LUCI=1
    ;;
  no)
    WANT_LUCI=0
    ;;
  auto)
    if [ "$PKG_MGR" = opkg ]; then
      if opkg list-installed 2>/dev/null | grep -q '^luci-base '; then
        WANT_LUCI=1
      fi
    elif apk info -e luci-base >/dev/null 2>&1; then
      WANT_LUCI=1
    fi
    if [ "$WANT_LUCI" = 0 ] && [ -d /usr/share/luci ]; then
      WANT_LUCI=1
    fi
    ;;
esac
if [ "$WANT_LUCI" = 1 ] && [ -z "$LUCI_URL" ]; then
  if [ "$LUCI_MODE" = yes ]; then
    die "Release $TAG 缺少 luci-app-printbridge 安装包"
  fi
  warn "未找到 LuCI 菜单包，跳过 LuCI 安装"
  WANT_LUCI=0
fi

download_asset "$SUM_URL" "$SUM_API_URL" "$TMP/SHA256SUMS" || \
  die "下载 SHA256SUMS 失败。若路由器无法访问 github.com，请确认能访问 api.github.com 与 release-assets.githubusercontent.com，且可安装 curl"
download_asset "$MAIN_URL" "$MAIN_API_URL" "$TMP/$MAIN_NAME" || die "下载主程序包失败：$MAIN_NAME"
if [ "$WANT_LUCI" = 1 ]; then
  download_asset "$LUCI_URL" "$LUCI_API_URL" "$TMP/$LUCI_NAME" || die "下载 LuCI 包失败：$LUCI_NAME"
fi

sha256_of() {
  if command -v sha256sum >/dev/null 2>&1; then
    sha256sum "$1" | awk '{print $1}'
  elif command -v busybox >/dev/null 2>&1; then
    busybox sha256sum "$1" | awk '{print $1}'
  else
    die "缺少 sha256sum，无法校验安装包"
  fi
}

verify_sha256() {
  name=$1
  expected=$(awk -v f="$name" '$2==f || $2=="*"f {print $1; exit}' "$TMP/SHA256SUMS")
  [ -n "$expected" ] || die "SHA256SUMS 中未找到 $name"
  actual=$(sha256_of "$TMP/$name")
  [ "$actual" = "$expected" ] || \
    die "$name SHA-256 校验失败（期望 $expected，实际 $actual）"
  log "SHA-256 校验通过：$name"
}

verify_sha256 "$MAIN_NAME"
if [ "$WANT_LUCI" = 1 ]; then
  verify_sha256 "$LUCI_NAME"
fi

install_pkg() {
  pkg_file=$1
  if [ "$PKG_MGR" = opkg ]; then
    opkg install "$pkg_file"
  else
    apk add --allow-untrusted "$pkg_file"
  fi
}

log "更新软件包索引..."
if [ "$PKG_MGR" = opkg ]; then
  opkg update || warn "opkg update 失败，将继续尝试安装（如缺少依赖会失败）"
else
  apk update || warn "apk update 失败，将继续尝试安装（如缺少依赖会失败）"
fi

log "安装主程序包：$MAIN_NAME"
install_pkg "$TMP/$MAIN_NAME" || \
  die "主程序安装失败。请确认已连接互联网且软件源可用（kmod-usb-core 等依赖需在线安装）"

if [ "$WANT_LUCI" = 1 ]; then
  log "安装 LuCI 菜单包：$LUCI_NAME"
  install_pkg "$TMP/$LUCI_NAME" || die "LuCI 菜单包安装失败"
  if [ -x /etc/init.d/rpcd ]; then
    /etc/init.d/rpcd restart || warn "rpcd 重启失败，请手动执行 /etc/init.d/rpcd restart"
  fi
fi

if [ ! -x /etc/init.d/printbridge ]; then
  die "安装后未找到 /etc/init.d/printbridge"
fi
/etc/init.d/printbridge enable >/dev/null 2>&1 || warn "无法设置 printbridge 开机自启"
if ! /etc/init.d/printbridge restart >/dev/null 2>&1; then
  /etc/init.d/printbridge start >/dev/null 2>&1 || warn "服务启动失败，请查看：logread -e printbridge"
fi
sleep 2
if pidof printbridge >/dev/null 2>&1; then
  log "PrintBridge 服务已启动"
else
  warn "PrintBridge 服务未运行，请查看：logread -e printbridge"
fi

LAN_IP=""
if command -v ubus >/dev/null 2>&1; then
  LAN_IP=$(ubus call network.interface.lan status 2>/dev/null | tr -d ' \t\r\n' | \
    tr ',' '\n' | sed -n 's/.*"address":"\([0-9][0-9.]*\)".*/\1/p' | head -n1)
fi
if [ -z "$LAN_IP" ] && command -v ip >/dev/null 2>&1; then
  LAN_IP=$(ip -4 addr show 2>/dev/null | \
    awk '/inet / {sub(/\/.*/,"",$2); if ($2 != "127.0.0.1") {print $2; exit}}')
fi
HOST_PART=${LAN_IP:-<路由器IP>}

WARN_PIN=0
CONF=/etc/printbridge/printbridge.conf
if [ -f "$CONF" ] && \
   [ "$(sed -n 's/^pin=//p' "$CONF" | head -n1 | tr -d '\r')" = "12345678" ]; then
  WARN_PIN=1
fi

cat <<EOF
[$PROG] 安装完成：$TAG
  网页管理与打印：http://$HOST_PART:8080/
  IPP 打印地址：  ipp://$HOST_PART:631/ipp/print
  配置文件：      $CONF
EOF
if [ "$WANT_LUCI" = 1 ]; then
  echo "  LuCI 菜单：     服务 -> PrintBridge 打印"
fi
if [ "$WARN_PIN" = 1 ]; then
  warn "当前仍使用默认 PIN，请修改 $CONF 中的 pin 后执行 /etc/init.d/printbridge restart"
fi
