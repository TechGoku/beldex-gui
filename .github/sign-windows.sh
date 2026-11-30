#!/bin/bash
# sign-windows.sh FILE: Authenticode-sign one Windows file in place (SHA-256, RFC 3161 timestamp) with
# osslsigncode. WIN_SIGN_PFX is a PKCS#12 certificate file, WIN_SIGN_PASSFILE a file holding its password.
set -euo pipefail
f=$1
out="$f.signed"
osslsigncode sign -pkcs12 "$WIN_SIGN_PFX" -readpass "$WIN_SIGN_PASSFILE" -h sha256 \
    -n "Beldex Wallet" -i "https://beldex.io" -ts "${WIN_SIGN_TIMESTAMP:-http://timestamp.digicert.com}" \
    -in "$f" -out "$out"
mv -f "$out" "$f"
