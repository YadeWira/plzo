import sys, ctypes; sys.path.insert(0,'tools'); import oracle as o
lib = ctypes.CDLL(sys.argv[1]); data = open(sys.argv[2],'rb').read(); k = sys.argv[3] if len(sys.argv)>3 else '1'
bits={'1':14,'1_11':11,'1_12':12,'1_15':15}[k]
ref = o.compress(f'lzo1x_{k}_compress', data)
dst = ctypes.create_string_buffer(len(data)*2+100); dl = ctypes.c_size_t(0); wrk = ctypes.create_string_buffer(1<<20)
lib.plzo_1x_1_compress_bits(data, ctypes.c_size_t(len(data)), dst, ctypes.byref(dl), wrk, bits)
ours = dst.raw[:dl.value]
def tokens(s):
    # walk 1X stream, list tokens (pos_in_stream, kind, len, off, lits, outpos)
    ip=0; op=0; state=0; res=[]
    if s[0]>17:
        t=s[0]-17; res.append((0,'L',t,0,0,op)); ip=1+t; op+=t; state=t if t<4 else 4
    while ip < len(s):
        t=s[ip]; st=ip; ip+=1
        if t<16:
            if state==0:
                if t==0:
                    z=0
                    while s[ip]==0: ip+=1; z+=1
                    t=15+255*z+s[ip]; ip+=1
                t+=3; res.append((st,'L',t,0,0,op)); ip+=t; op+=t; state=4; continue
            n=s[ip]; ip+=1; off=(t>>2)+(n<<2)+(2049 if state==4 else 1); ln=3 if state==4 else 2; lits=t&3; kind='M1'
        elif t>=64:
            n=s[ip]; ip+=1; ln=(t>>5)+1; off=1+((t>>2)&7)+(n<<3); lits=t&3; kind='M2'
        else:
            if t>=32:
                ln=t&31; kind='M3'
                if ln==0:
                    z=0
                    while s[ip]==0: ip+=1; z+=1
                    ln=31+255*z+s[ip]; ip+=1
                v=s[ip]|s[ip+1]<<8; ip+=2; off=1+(v>>2)
            else:
                hi=(t&8)<<11; ln=t&7; kind='M4'
                if ln==0:
                    z=0
                    while s[ip]==0: ip+=1; z+=1
                    ln=7+255*z+s[ip]; ip+=1
                v=s[ip]|s[ip+1]<<8; ip+=2; off=hi+(v>>2)
                if off==0: res.append((st,'EOS',0,0,0,op)); break
                off+=16384
            ln+=2; lits=v&3
        res.append((st,kind,ln,off,lits,op)); op+=ln+lits; ip+=lits; state=lits
    return res
a=tokens(ref); b=tokens(ours)
i=0
while i<min(len(a),len(b)) and a[i]==b[i]: i+=1
print('n=',len(data),'ref tokens',len(a),'ours',len(b),'first token diff',i)
for j in range(max(0,i-3), min(i+4, max(len(a),len(b)))):
    print(' ref ', a[j] if j<len(a) else None, '  ours', b[j] if j<len(b) else None)
