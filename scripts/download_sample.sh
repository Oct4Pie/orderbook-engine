#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p data
file=12302019.NASDAQ_ITCH50.gz
expected=ef03df46a27e6bda4dead017f84c2e3979df7211f02c7868b51d53fceb99c689
verify() {
  if command -v sha256sum >/dev/null; then
    printf '%s  %s\n' "$expected" "$1" | sha256sum -c - >&2
  else
    printf '%s  %s\n' "$expected" "$1" | shasum -a 256 -c - >&2
  fi
}
if [[ -f data/$file ]]; then
  verify "data/$file"
else
  partial="data/$file.part"
  curl --disable --fail --location --proto '=https' --proto-redir '=https' \
    --retry 3 --connect-timeout 15 --speed-limit 1024 --speed-time 60 --continue-at - \
    "https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/$file" -o "$partial"
  if ! verify "$partial"; then
    rm -f -- "$partial"
    exit 1
  fi
  mv "$partial" "data/$file"
fi
printf '%s\n' "data/$file"
