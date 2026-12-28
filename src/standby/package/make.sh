#!/bin/sh
# Builds g1power.tar from the tested binary and scripts.
set -e; cd "$(dirname "$0")"; mkdir -p root/usr/bin
cp ../g1ctl root/usr/bin/g1ctl; cp ../g1power root/usr/bin/g1power; cp ../g1cycle g1cycle
find root g1cycle install.sh -type f ! -name SHA256SUMS | sort | xargs sha256sum | sed 's/ \*/  /' > SHA256SUMS
tar --owner=0 --group=0 --numeric-owner -cf g1power.tar root g1cycle install.sh SHA256SUMS; sha256sum g1power.tar
