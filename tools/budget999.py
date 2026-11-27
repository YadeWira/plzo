import sys, glob; sys.path.insert(0,'tools'); import oracle as o, tok1x
def h3(a,b,c): return ((0x9f5f*(((a<<5^b)<<5)^c))>>5)&16383
lv=int(sys.argv[1]); full=int(sys.argv[2]); N=int(sys.argv[3])
for f in sys.argv[4:]:
    d=open(f,'rb').read()[:N]
    toks=tok1x.tokens(o.compress_level('lzo1x_999_compress_level',d,lv))
    hist=[]
    for ti,(kind,ln,off,lits,p) in enumerate(toks):
        hist.append((kind,ln,off,lits,p))
        if kind[0]!='M' or ln<3: continue
        hk=h3(*d[p:p+3]); key=d[p:p+3]; prog=[]; best=0; idx=0; refidx=None
        for o_ in range(1,min(p,49151)+1):
            q=p-o_
            if h3(*d[q:q+3])!=hk: continue
            k=0
            if d[q:q+3]==key:
                while p+k<len(d) and k<2048 and d[q+k]==d[p+k]: k+=1
            if o_==off and refidx is None: refidx=idx
            if k>best: best=k; prog.append((idx,o_,k))
            idx+=1
            if idx>full+5: break
        # budget range consistent with ref choice (ignoring better-match/truncation)
        imp=[i for i,o_,k in prog]
        if refidx is None or refidx not in imp: continue
        j=imp.index(refidx); lo=refidx+1; hi=imp[j+1] if j+1<len(imp) else 10**9
        if not (lo<=full<hi):
            print(f[-14:], p, (kind,ln,off), 'budget in [%d,%d]'%(lo,hi), 'prev', hist[-4:-1])
