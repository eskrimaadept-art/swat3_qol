#!/bin/sh
# package.sh <version> : builds and zips dsound.dll + swat3ragdoll.ini + README.txt
set -e
cd "$(dirname "$0")"
./build.sh
V=$1; OUT=build/SWAT3-ragdoll-$V
rm -rf $OUT && mkdir -p $OUT
cp build/dsound.dll dist/swat3ragdoll.ini dist/README.txt $OUT/
(cd $OUT && rm -f ../SWAT3-ragdoll-$V.zip && zip -q ../SWAT3-ragdoll-$V.zip *)
echo "build/SWAT3-ragdoll-$V.zip"
