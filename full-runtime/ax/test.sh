#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p private/ax-tests
flags=(-std=c++20 -O1 -fwrapv -Iresearch/gc-recomp/runtime/include -Ifull-runtime/ax)
if [[ "${FB_SANITIZE:-0}" == 1 ]]; then flags+=(-fsanitize=address,undefined -fno-omit-frame-pointer -g); fi
g++ "${flags[@]}" full-runtime/ax/{ax,DolphinAX,DSPAccelerator,test_ax}.cpp -o private/ax-tests/ax-test
private/ax-tests/ax-test
ulimit -c 0
for mode in bad short unknown08 task; do
  set +e
  private/ax-tests/ax-test "$mode" >"private/ax-tests/rejected-$mode.txt" 2>&1
  code=$?
  set -e
  if [[ "$code" != 134 ]]; then echo "Expected abort for $mode, got $code" >&2; exit 1; fi
done
echo 'PASS AX: malformed/truncated/unimplemented commands and unexpected mail fail explicitly'
