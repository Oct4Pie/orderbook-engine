#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p data
file=12302019.NASDAQ_ITCH50.gz
expected=ef03df46a27e6bda4dead017f84c2e3979df7211f02c7868b51d53fceb99c689
if [[ ! -f data/$file ]]; then
  curl --fail --location --retry 3 --continue-at - \
    "https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/$file" -o "data/$file.part"
  if command -v sha256sum >/dev/null; then
    printf '%s  %s\n' "$expected" "data/$file.part" | sha256sum -c - >&2
  else
    printf '%s  %s\n' "$expected" "data/$file.part" | shasum -a 256 -c - >&2
  fi
  gzip -t "data/$file.part"
  mv "data/$file.part" "data/$file"
fi
printf '%s\n' "data/$file"
