import sys
def h3(a,b,c): return ((0x9f5f*(((a<<5^b)<<5)^c))>>5)&16383
d=open(sys.argv[1],'rb').read()[:100000]
for p in map(int, sys.argv[2:]):
    hk=h3(*d[p:p+3]); out=[]
    for off in range(1, min(p,49151)+1):
        q=p-off
        if h3(*d[q:q+3])==hk:
            k=0
            if d[q:q+3]==d[p:p+3]:
                while p+k<len(d) and k<2048 and d[q+k]==d[p+k]: k+=1
            out.append((len(out),off,k))
    best=0; prog=[]
    for i,o,k in out:
        if k>best: best=k; prog.append((i,o,k))
    print(p, 'chainlen', len(out), 'progress', prog)
