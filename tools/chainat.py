import sys
d=open(sys.argv[1],'rb').read()[:100000]
for p in map(int, sys.argv[2:]):
    key=d[p:p+3]; out=[]
    for off in range(1, min(p,49151)+1):
        q=p-off
        if d[q:q+3]==key:
            k=0
            while p+k<len(d) and k<2048 and d[q+k]==d[p+k]: k+=1
            out.append((len(out),off,k))
    print(p, key, out[:8])
