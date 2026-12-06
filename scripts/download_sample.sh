#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p data
file=12302019.NASDAQ_ITCH50.gz
if [[ ! -f data/$file ]]; then
  curl --fail --location --retry 3 --continue-at - \
    "https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/$file" -o "data/$file.part"
  gzip -t "data/$file.part"
  mv "data/$file.part" "data/$file"
fi
printf '%s\n' "data/$file"
