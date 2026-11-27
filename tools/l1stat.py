import sys, glob; sys.path.insert(0,'tools'); import oracle as o, tok1x
from collections import Counter
lv=int(sys.argv[1]); N=int(sys.argv[2]); budget=int(sys.argv[3])
c=Counter(); ex=[]
for f in sorted(glob.glob('/mnt/IA_LAB/agentes/plzo/corpus/text_*'))[:15]:
    d=open(f,'rb').read()[:N]
    toks=tok1x.tokens(o.compress_level('lzo1x_999_compress_level',d,lv))
    prevlen=0; prevkind=''
    for kind,ln,off,lits,p in toks:
        if kind[0]!='M':
            if kind in('L','l'): prevkind='lit'
            continue
        key=d[p:p+3]; chain=[]
        if ln>=3:
            for o_ in range(1,min(p,49151)+1):
                q=p-o_
                if d[q:q+3]==key:
                    k=0
                    while p+k<len(d) and k<2048 and d[q+k]==d[p+k]: k+=1
                    chain.append((o_,k))
                    if len(chain)>=budget+2: break
            ri=[i for i,(o_,k) in enumerate(chain) if o_==off]
            ri=ri[0] if ri else -1
            # index of best within budget
            win=chain[:budget]; bi=max(range(len(win)),key=lambda i:(win[i][1],-i)) if win else -1
            c[(ri==bi)]+=1
            if ri!=bi and len(ex)<25: ex.append((f[-12:],p,'ref idx',ri,'len',ln,'best idx',bi,win[bi] if bi>=0 else None,'prevlen',prevlen,prevkind,'lits?'))
        prevlen=ln; prevkind=kind
print(c)
for e in ex: print(*e)
