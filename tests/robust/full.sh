#!/bin/bash
R=${ROB:?set ROB to a folder with orig/: the sample files}; F=$R/full
L=${LZOP_BIN:-lzop}; P=${PLZO:-$PWD/build/plzo}
cat $R/orig/* $R/orig/* > $R/big; $L -3 -c $R/big > $R/big.lzo; ls -la $R/big $R/big.lzo
mkdir -p $F && sudo -n mount -t tmpfs -o size=4m,uid=$(id -u),gid=$(id -g) tmpfs $F && df -h $F | tail -1
show() { ls -la $F | tail -n +4; }
clean() { find $F -mindepth 1 -maxdepth 1 -delete; }
echo "--- disk full, new output"
$P x -q -o $F/p $R/big.lzo; echo plzo rc=$?; show; clean
$L -d -q -o $F/l $R/big.lzo; echo lzop rc=$?; show; clean
echo "--- disk full, over an old file (-f)"
echo OLDCONTENT > $F/p; $P x -q -f -o $F/p $R/big.lzo; echo plzo rc=$?; head -c 11 $F/p | od -c | head -1; show; clean
echo OLDCONTENT > $F/l; $L -d -q -f -o $F/l $R/big.lzo; echo lzop rc=$?; head -c 11 $F/l | od -c | head -1; show; clean
sudo -n umount $F && rmdir $F
