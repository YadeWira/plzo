"""Tokenize an LZO1Z stream: (kind, len, off, lits, outpos); kind R = reuse of the last offset."""
def tokens(s):
    ip=0; op=0; state=0; res=[]; last=0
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
            n=s[ip]; ip+=1; off=(t<<6)+(n>>2)+(1793 if state==4 else 1); ln=3 if state==4 else 2; lits=n&3; kind='M1L' if state==4 else 'M1'
        elif t>=64:
            ln=(t>>5)+1
            if (t&0x1c)==0x1c: off=last; lits=t&3; kind='R'
            else: n=s[ip]; ip+=1; off=1+((t&0x1f)<<6)+(n>>2); lits=n&3; kind='M2'
        else:
            if t>=32:
                ln=t&31; kind='M3'
                if ln==0:
                    z=0
                    while s[ip]==0: ip+=1; z+=1
                    ln=31+255*z+s[ip]; ip+=1
                v=s[ip]<<8|s[ip+1]; ip+=2; off=1+(v>>2)
            else:
                hi=(t&8)<<11; ln=t&7; kind='M4'
                if ln==0:
                    z=0
                    while s[ip]==0: ip+=1; z+=1
                    ln=7+255*z+s[ip]; ip+=1
                v=s[ip]<<8|s[ip+1]; ip+=2; off=hi+(v>>2)
                if off==0: res.append(('EOS',0,0,0,op)); break
                off+=16384
            ln+=2; lits=v&3
        res.append((kind,ln,off,lits,op)); last=off; op+=ln
        if lits: res.append(('l',lits,0,0,op))
        op+=lits; ip+=lits; state=lits
    return res
