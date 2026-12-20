#!/bin/sh
# ESP-IDF に依存しない部品を PC だけで試す
set -e
cd "$(dirname "$0")"
o=$(mktemp); trap 'rm -f "$o"' EXIT
for t in frame_test vcard_test; do
    gcc -std=gnu11 -Wall -Wextra -Werror -fsanitize=undefined,address -o "$o" "$t.c"
    echo "$t: $("$o")"
done
