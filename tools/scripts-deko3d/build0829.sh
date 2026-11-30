#!/usr/bin/env bash
cd /mnt/c/Users/Usuario/Documents/port/serenia/lostkingdoms2-switch
bash scripts/build-portable-host.sh > /tmp/host0829.log 2>&1
echo "host=$?"
grep -E "tests passed|Failed|FAILED|\*\*\*|error:" /tmp/host0829.log | head
grep -E "error:" private/portable-runtime/build.log | head
bash scripts/build-full-switch.sh
echo "sw=$?"
grep -E "error:" private/switch-runtime/build.log | head
strings private/switch-runtime/lostkingdoms2-switch.nro | grep -m1 "native port"
