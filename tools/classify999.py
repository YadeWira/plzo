import sys, glob, bisect; sys.path.insert(0,'tools'); import oracle as o, tok1x
from collections import defaultdict, Counter
LV=int(sys.argv[1]); FULL=int(sys.argv[2]); RED=FULL//4
def h3(a,b,c): return ((0x9f5f*(((a<<5^b)<<5)^c))>>5)&16383
rows=[]
for f in sys.argv[4:]:
    d=open(f,'rb').read()[:int(sys.argv[3])]; n=len(d)
    hs=[h3(d[i],d[i+1],d[i+2]) for i in range(n-2)]
    buck=defaultdict(list)
    for i,h in enumerate(hs): buck[h].append(i)
    def prog(p, maxn=FULL+2):
        if p>=n-2: return []
        L=buck[hs[p]]; j=bisect.bisect_left(L,p)-1; out=[]; best=0; idx=0
        while j>=0 and idx<maxn:
            q=L[j]
            if p-q>49151: break
            k=0
            if d[q:q+3]==d[p:p+3]:
                while p+k<n and k<2048 and d[q+k]==d[p+k]: k+=1
            if k>best: best=k; out.append((idx,p-q,k))
            idx+=1; j-=1
        return out
    toks=tok1x.tokens(o.compress_level('lzo1x_999_compress_level',d,LV))
    prev=[]
    for kind,ln,off,lits,p in toks:
        if kind[0]=='M' and ln>=3:
            pr=prog(p)
            def best_within(b):
                r=None
                for idx,of,k in pr:
                    if idx<b: r=(of,k)
                return r
            bf=best_within(FULL); br=best_within(RED)
            if bf!=br and bf and br:
                cls='full' if (off,ln)==bf else ('red' if (off,ln)==br else 'other')
                pk=prev[-1] if prev else None; pm=[t for t in prev if t[0][0]=='M']
                lastm=pm[-1] if pm else None
                ri=[i for i,of,k in pr if (of,k)==(off,ln)]
                nxt=[i for i,of,k in pr if i>(ri[0] if ri else 999)]
                chl=sum(1 for q in buck[hs[p]] if q<p and p-q<=49151)
                rows.append((cls, lastm[1] if lastm else 0, pk[0] if pk else '', (pk[1] if pk and pk[0] in('l','L') else 0), f[-12:], p, 'budget[%s,%s)'%(ri[0]+1 if ri else '?', nxt[0]+1 if nxt else '?'), 'chainlen',chl, 'p%%49152=%d'%(p%49152)))
        prev.append((kind,ln,off,lits,p))
c=Counter((r[0], 'Lprev>=%d'%8 if r[1]>=8 else 'Lprev<8', 'afterlit' if r[2] in ('l','L') else 'aftermatch') for r in rows)
for k,v in sorted(c.items()): print(k,v)
for r in rows:
    if r[0]!='full': print(r)
