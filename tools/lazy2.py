import sys, glob; sys.path.insert(0,'tools'); import oracle as o, tok1x
from model999 import *
rows=[]
for f in sys.argv[3:]:
    d=open(f,'rb').read()[:int(sys.argv[2])]; lv=int(sys.argv[1]); bt=best_table(d)
    toks=tok1x.tokens(o.compress_level('lzo1x_999_compress_level',d,lv))
    ms={p:(ln,off) for k,ln,off,l,p in toks if k[0]=='M'}
    p=0; lits=0; n=len(d)
    while p<n:
        L,best=bt[p]; off=best.get(L)
        if codable(L,off,lits) and p+2<n:
            L1,b1=bt[p+1]; L2,b2=bt[p+2]
            if L2 > L and not (L1 > L and L1 >= L + max(0, 1+litpen(lits,lits+1)+2*(clen(L1,b1[L1],lits+1)-clen(L,off,lits)))):
                g2 = 2+litpen(lits,lits+2)+2*(clen(L2,b2[L2],lits+2)-clen(L,off,lits))
                what = ms.get(p)
                rows.append(('took %s'%(what,) if what else 'skip(next ref %s)'%([ (q,ms[q]) for q in (p+1,p+2) if q in ms],), 'L=%d off=%d c=%d lits=%d | L1=%d off1=%s | L2=%d off2=%d c2=%d g2=%d tr2=%s' % (L,off,clen(L,off,lits),lits,L1,b1.get(L1),L2,b2[L2],clen(L2,b2[L2],lits+2),g2,best.get(2)), f[-14:], p))
        if p in ms: p+=ms[p][0]; lits=0
        else: p+=1; lits+=1
for r in rows: print(*r)
