#!/bin/sh
# Optional Authenticode test-signing helper for compiled ARM64 .sys drivers.
# Usage: sign_pe.sh <unsigned.sys> <output.sys> [description]
#
# Signing priority:
#   1. osslsigncode (when SIGN_PFX + SIGN_PFX_PASS are set)
#   2. sbsign       (when SIGN_KEY + SIGN_CRT PEM paths are set, or auto-detected
#                    in $KMDF_TOOLCHAIN/test-cert/garnet-test.{key,crt})
#   3. Unsigned copy (for WinPE nointegritychecks / on-device PowerShell signing)
set -eu

IN="$1"
OUT="$2"
DESC="${3:-Garnet WoA ARM64 Kernel Driver}"

_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
_REPO_ROOT=$(CDPATH= cd -- "$_DIR/../.." && pwd)
_TC="${KMDF_TOOLCHAIN:-$_REPO_ROOT/../kmdf-toolchain}"

# 1) osslsigncode if configured
OSB=""
if command -v osslsigncode >/dev/null 2>&1; then
  OSB=$(command -v osslsigncode)
elif [ -x "$_TC/osslsigncode-pkg/usr/bin/osslsigncode" ]; then
  OSB="$_TC/osslsigncode-pkg/usr/bin/osslsigncode"
fi

if [ -n "$OSB" ] && [ -n "${SIGN_PFX:-}" ] && [ -n "${SIGN_PFX_PASS:-}" ] && [ -f "$SIGN_PFX" ]; then
  rm -f "$OUT"
  "$OSB" sign -pkcs12 "$SIGN_PFX" -pass "$SIGN_PFX_PASS" -h sha256 \
    -n "$DESC" -i "https://github.com/SNchipset-R/garnet-woa" \
    -in "$IN" -out "$OUT" >/dev/null
  if [ -n "${SIGN_CER:-}" ] && [ -f "$SIGN_CER" ]; then
    "$OSB" verify -in "$OUT" -CAfile "$SIGN_CER" >/dev/null
  fi
  echo "Signed (osslsigncode): $OUT"
  exit 0
fi

# 2) sbsign (native Linux Authenticode PE/COFF SHA-256 signer)
KEY="${SIGN_KEY:-$_TC/test-cert/garnet-test.key}"
CRT="${SIGN_CRT:-$_TC/test-cert/garnet-test.crt}"
if command -v sbsign >/dev/null 2>&1 && [ -f "$KEY" ] && [ -f "$CRT" ]; then
  rm -f "$OUT"
  if sbsign --key "$KEY" --cert "$CRT" --output "$OUT" "$IN" >/dev/null 2>&1; then
    if command -v sbverify >/dev/null 2>&1; then
      sbverify --cert "$CRT" "$OUT" >/dev/null 2>&1 || true
    fi
    echo "Signed (sbsign/Authenticode SHA-256): $OUT"
    exit 0
  fi
fi

# 3) Fallback: copy unsigned binary
cp -f "$IN" "$OUT"
echo "Staged unsigned driver (sign with test cert or enable nointegritychecks): $OUT"
