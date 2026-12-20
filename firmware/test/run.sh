#!/bin/sh
# フレームの組み立て・読み取りを PC だけで試す
set -e
o=$(mktemp); trap 'rm -f "$o"' EXIT
gcc -std=gnu11 -Wall -Wextra -Werror -fsanitize=undefined,address -o "$o" "$(dirname "$0")/frame_test.c"
"$o"
