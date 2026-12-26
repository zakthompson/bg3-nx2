# replay_drawing.py <log with BG3_TURNS=2>: plays the drawing of each recorded frame again on six threads; then with long jobs split. Rough: who waits for whom is guessed from the times
import sys,heapq,statistics as st
frames=[]
for l in open(sys.argv[1],errors='replace'):
    if l.startswith('[line] frame'): frames.append((l,[]))
    elif l.startswith('[line]') and frames:
        x=l.split()
        if len(x)==10: frames[-1][1].append([x[1],float(x[2]),float(x[3]),None if x[4]=='-' else float(x[4]),int(x[5]),x[6],x[7],int(x[8])])
T=['GameThread','main']+['WT/High/WT_%d'%i for i in range(4)]
GATE,SUN,JOIN='1424e8540','1423970d0','142608e70'
def build(f):
    h,jobs=f; x=h.replace(',','').split(); end=float(x[5]); J=[]
    for j in sorted((j for j in jobs if j[4]==0 and j[0] in T and j[2]>0),key=lambda j:j[1]):
        J.append(dict(t=j[0],b=max(j[1],0),e=min(j[2],end),r=j[3],run=j[5],q=j[7],on=j[1]<0))
    J=[j for j in J if j['b']<end]
    for i,j in enumerate(J):
        r=j['r'] if j['r'] is not None and j['r']<=j['b'] else None; own=[k for k in range(i) if J[k]['t']==j['t']]
        if j['on'] or (r is not None and r<=0): j['p'],j['off']=[],max(r or 0,0); continue
        if r is None: # nobody knows: goes on where its thread was
            j['p']=[own[-1]] if own else []; j['off']=j['b']-(J[own[-1]]['e'] if own else 0); j['pin']=True; continue
        done=[k for k in range(len(J)) if k!=i and J[k]['e']<=r+.03 and J[k]['b']<j['b']]; k=max(done,key=lambda k:J[k]['e'],default=None)
        inside=[k for k in range(len(J)) if k!=i and J[k]['b']<r<J[k]['e'] and J[k]['q'] in(0,1)]
        if k is not None and r-J[k]['e']<.12: j['p'],j['off']=[k],max(0,r-J[k]['e'])
        else: j['p'],j['off']=[],r
        if j['run']==JOIN: j['p']+=[k for k in done if J[k]['run'] in(GATE,SUN)]
    return J,end
def play(J,end,split):
    # split: {run:(share that can be split, into how many)}
    N=[]; map_={}
    for i,j in enumerate(J):
        d=j['e']-j['b']; n=dict(d=d,p=[map_[k] for k in j['p'] if k in map_],off=j['off'],key=j['b'],pin=j['t'] if j['on'] else None,draw=j['q'] in(0,1))
        if j['run'] in split and not j['on'] and d>1:
            s,k=split[j['run']]; part=d*s/k+.03; ids=[]
            for a in range(k): m=dict(n); m['d']=part; m['key']=j['b']+a*1e-4; N.append(m); ids.append(len(N)-1)
            N.append(dict(d=d*(1-s),p=ids,off=.02,key=j['b'],pin=None,draw=True)); map_[i]=len(N)-1
        else: N.append(n); map_[i]=len(N)-1
    done={}; free={t:0. for t in T}; left=set(range(len(N)))
    while left:
        ready=[(max([done[p] for p in N[i]['p']]+[0])+N[i]['off'],N[i]['key'],i) for i in left if all(p in done for p in N[i]['p'])]
        if not ready: return None
        # the job that can begin first
        best=None
        for r,key,i in ready:
            t=N[i]['pin'] or min(T,key=lambda t:(max(free[t],r),t)); b=max(free[t],r)
            if best is None or (b,key)<best[:2]: best=(b,key,i,t)
        b,_,i,t=best; done[i]=free[t]=b+N[i]['d']; left.discard(i)
    return max(done[i] for i in done if N[i]['draw'])
R=[]; ways={'as it is':{},'camera in 2':{GATE:(.8,2)},'both in 2':{GATE:(.8,2),SUN:(.85,2)},'both in 3':{GATE:(.8,3),SUN:(.85,3)},'recording 142884800, 1424d4b00, 1423aae30 in 2':{'142884800':(.95,2),'1424d4b00':(.95,2),'1423aae30':(.95,2)}}
ways['both in 3 and the recording in 2']={**ways['both in 3'],**list(ways.values())[4]}
real=[]; out={w:[] for w in ways}
for f in frames:
    J,end=build(f); r={w:play(J,end,s) for w,s in ways.items()}
    if None in r.values(): continue
    real.append(max(j['e'] for j in J if j['q'] in(0,1)))
    for w in ways: out[w].append(r[w])
base=out['as it is']; print(len(real),'frames; measured %.2f, replayed %.2f, differs by %.2f on average'%(st.mean(real),st.mean(base),st.mean(abs(a-b) for a,b in zip(real,base))))
for w in ways: 
    d=[a-b for a,b in zip(base,out[w])]; print('%-50s %.2f ms, saves %.2f (median %.2f)'%(w,st.mean(out[w]),st.mean(d),st.median(d)))
