#!/bin/bash
R=${ROB:?set ROB to a folder with orig/: the sample files}; W=$R/w
L=${LZOP_BIN:-lzop}; P=${PLZO:-$PWD/build/plzo}
rm -rf $W; mkdir -p $W; cd $W
$L -3 -c $R/orig/f2 > a.lzo
echo "=== symlink as output name"
for t in plzo lzop; do
  for force in "" "-f"; do
    rm -f target out; echo TARGET > target; ln -s target out
    if [ $t = plzo ]; then $P x -q $force -o out a.lzo 2>&1 | head -1; rc=${PIPESTATUS[0]}; else $L -d -q $force -o out a.lzo 2>&1 | head -1; rc=${PIPESTATUS[0]}; fi
    echo "$t $force rc=$rc out:$( [ -L out ] && echo link || echo file) target:$(head -c 6 target | tr -dc 'A-Z' ; echo -n " $(stat -c %s target)B")"
  done
  rm -f out; ln -s dangling out
  if [ $t = plzo ]; then $P x -q -f -o out a.lzo >/dev/null 2>&1; else $L -d -q -f -o out a.lzo >/dev/null 2>&1; fi
  echo "$t -f dangling: dangling target created: $( [ -e dangling ] && echo yes || echo no)"; rm -f dangling out
done
echo "=== fsync on extract"
for t in plzo lzop; do rm -f o1
  if [ $t = plzo ]; then strace -f -qq -e trace=fsync,fdatasync,sync_file_range -o st.$t $P x -q -o o1 a.lzo; else strace -f -qq -e trace=fsync,fdatasync,sync_file_range -o st.$t $L -d -q -o o1 a.lzo; fi
  echo "$t: $(grep -c . st.$t) sync calls: $(cut -d' ' -f2- st.$t | cut -c1-30 | sort | uniq -c | tr '\n' ';')"
done
echo "=== version needed from the future"
python3 - <<'PY'
import zlib
d = bytearray(open('a.lzo','rb').read())
# lzop header after 9-byte magic: version(2) lib_version(2) version_needed(2) method level flags(4) ...
d[13:15] = (0x7000).to_bytes(2,'big')
# header checksum: adler32 of header bytes from 9 up to the checksum; find header end: flags F_H_CRC32? default adler32
flags = int.from_bytes(d[17:21],'big')
n = 9+2+2+2+1+1+4+4+4+4 # +mode mtime_low mtime_high
nl = d[n]; hend = n+1+nl
a = zlib.adler32(bytes(d[9:hend])) & 0xffffffff
d[hend:hend+4] = a.to_bytes(4,'big')
open('future.lzo','wb').write(d)
PY
rm -f o2 o3
$P x -q -o o2 future.lzo; echo "plzo rc=$? left:$( [ -e o2 ] && echo yes || echo no)"
$L -d -q -o o3 future.lzo; echo "lzop rc=$? left:$( [ -e o3 ] && echo yes || echo no)"
echo "=== kill -9 when the output appears (10 trials, big file)"
$L -3 -c $R/big > big.lzo
for t in plzo lzop; do partial=0; absent=0; temp=0
  for k in $(seq 1 10); do rm -f ko .plzo-tmp-*
    if [ $t = plzo ]; then $P x -q --no-sync -o ko big.lzo & else $L -d -q -o ko big.lzo & fi
    pid=$!
    for s in $(seq 1 20000); do if ls -A | grep -q -e '^ko$' -e '^\.plzo-tmp'; then break; fi; done
    kill -9 $pid 2>/dev/null; wait $pid 2>/dev/null
    if [ -e ko ]; then if cmp -s ko $R/big; then :; else partial=$((partial+1)); fi; else absent=$((absent+1)); fi
    ls -A | grep -q '^\.plzo-tmp' && temp=$((temp+1))
  done
  echo "$t: final name partial=$partial absent=$absent; hidden temp left=$temp"
done
