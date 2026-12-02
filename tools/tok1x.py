"""Tokenize an LZO1X stream into (kind, len, off, lits, outpos)."""
def tokens(s, variant='x'):
    ip=0; op=0; state=0; res=[]
    if s and s[0]>17:
        t=s[0]-17; res.append(('L',t,0,0,op)); ip=1+t; op+=t; state=t if t<4 else 4
    while ip < len(s):
        t=s[ip]; ip+=1
        if t<16:
            if state==0:
                if t==0:
                    z=0
                    while s[ip]==0: ip+=1; z+=1
                    t=15+255*z+s[ip]; ip+=1
                t+=3; res.append(('L',t,0,0,op)); ip+=t; op+=t; state=4; continue
            n=s[ip]; ip+=1; off=(t>>2)+(n<<2)+(((1025 if variant=='y' else 2049)) if state==4 else 1); ln=3 if state==4 else 2; lits=t&3; kind='M1L' if state==4 else 'M1'
        elif t>=64:
            n=s[ip]; ip+=1; lits=t&3; kind='M2'
            if variant=='y': ln=(t>>4)-1; off=1+((t>>2)&3)+(n<<2)
            else: ln=(t>>5)+1; off=1+((t>>2)&7)+(n<<3)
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
                if off==0: res.append(('EOS',0,0,0,op)); break
                off+=16384
            ln+=2; lits=v&3
        res.append((kind,ln,off,lits,op)); op+=ln
        if lits: res.append(('l',lits,0,0,op))
        op+=lits; ip+=lits; state=lits
    return res
