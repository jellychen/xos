"""Compare affine and sketch queries, with a third SMLib oracle for banded systems."""

import argparse
from collections import Counter, defaultdict
import json
from math import comb, cos, dist, fsum, isfinite, sin, tau
from pathlib import Path
from random import Random
from statistics import median
import struct
import subprocess


SEED = 803194
GROUPS = [
    [('canonical_axis_direction',3),('unit_axis_direction',3),('same_sense',3),
     ('signed_unit_angle',1),('orthonormal_axes',6),('axis_squared_axes',6),
     ('turn_between',4),('compose_turn',4)],
    [('scaling',16),('inverse',16),('inverse_unchecked',16),('is_rigid',1),
     ('projection_motion',6),('line_in_frame',6),('placed_axis',6),('pivot_displacement',3),
     ('span_along',2),('extent_along',1),('along_own_axes',1),('square_plane_offset',1)],
    [('solve_banded',0)],
    [('chord_coordinates',2),('counterclockwise_sweep',1),('same_circle',1),('note_beside',2),
     ('points_along_segment',-1),('opposed_segment_splits',4),('cut_a',1),('cut_b',1)],
    [('segment_point',2),('cubic_contains',1),('loop_signed_area',2),('loop_crosses_itself',1),('loop_circle',3),('region_extent_along',2),
     ('loop_holds',1),('segment_distance',1),('segment_crossings',-2),
     ('loop_distance',1),('loop_placement',1)],
]


def flatten(items):
    for v in items:
        if isinstance(v,(tuple,list)):
            yield from flatten(v)
        else:
            yield v


def record(i, kind, args, expected):
    row = ' '.join(map(str,flatten((i,kind,args))))+'\n'
    return i,kind,args,expected,row.encode()


def system(rng,n,b,mode):
    matrix = []
    solution = [rng.uniform(-1.,1.) for _ in range(n)]
    rhs = []
    scale = 10.**rng.randint(-6,6)
    for i in range(n):
        row = [rng.uniform(-1.,1.)*scale if 0<=i+j<n else 0. for j in range(-b,b+1)]
        row[b] = fsum(map(abs,row))+scale
        rhs.append(fsum(v*solution[i+j-b] for j,v in enumerate(row) if v))
        matrix.extend(row)
    threshold = 1.e-10
    if mode in (1,2,3):
        matrix[b] = [0.,0.,-scale,scale*1.e-13][mode]
        solution = [rhs[0]/matrix[b]] if mode==3 and n==1 else None
    if mode==4:
        threshold,solution=0.,None
    return (n,b,threshold,matrix,rhs),dict(solve_banded=solution)


def blend(points,params):
    for t in params:
        points=[tuple(x+(y-x)*t for x,y in zip(a,b)) for a,b in zip(points,points[1:])]
    return points[0]


def profile(rng,k):
    mode=k%20
    x,y=rng.uniform(-10,10),rng.uniform(-10,10)
    r=rng.uniform(.2,6.)
    a=rng.uniform(-3.,3.)
    t=rng.random()
    p=(x+r*(.4 if k%3 else 1.6),y+.3*r)
    direction=(cos(a),sin(a))
    oracle={}
    def rect(cx,cy,w):
        corners=[(cx-w,cy-w),(cx+w,cy-w),(cx+w,cy+w),(cx-w,cy+w)]
        return [(0,u,v) for u,v in zip(corners,corners[1:]+corners[:1])]
    other=rect(x,y,r*2)
    if mode<5:
        loop=rect(x,y,r)
        oracle.update(loop_signed_area=[4*r*r,0.],loop_crosses_itself=[0])
        shift=[0,1,4,0,.5][mode]
        other=rect(x+shift*r,y,(2 if mode==0 else 1)*r)
        oracle.update(loop_distance=[r*[1,0,2,0,0][mode]],loop_placement=[[0,3,1,2,3][mode]],
                      loop_holds=[int(k%3!=0)],segment_point=[x+r*(2*t-1),y-r])
        if mode==4:
            p=(x,y-r)
            oracle['loop_holds']=None
    elif mode<10:
        pieces=1+k%5
        step=(-1 if k%2 else 1)*tau/pieces
        loop=[(1,(x,y),r,a+j*step,step) for j in range(pieces)]
        if mode==9:
            loop[-1]=(*loop[-1][:-1],step*.7)
        else:
            dot=x*direction[0]+y*direction[1]
            oracle.update(loop_signed_area=[(.5 if step>0 else -.5)*tau*r*r,0.],loop_crosses_itself=[0],loop_circle=[x,y,r],loop_holds=[int(k%3!=0)],
                          region_extent_along=[dot-r,dot+r])
        if mode<9:
            other=[(1,(x+[0,0,1,4][mode-5]*r,y),r*(2 if mode==5 else 1),a,-tau)]
            oracle.update(loop_placement=[[0,2,3,1][mode-5]],loop_distance=[r*[1,0,0,2][mode-5]])
        angle=a+t*loop[0][-1]
        oracle['segment_point']=[x+r*cos(angle),y+r*sin(angle)]
    elif mode>=16:
        corners=[(x-r,y-r),(x+r,y+r),(x+r,y-r),(x-r,y+r)]
        loop=[(0,u,v) for u,v in zip(corners,corners[1:]+corners[:1])]
        if mode==16:
            oracle.update(loop_crosses_itself=[1],loop_signed_area=[0.,0.])
        elif mode==17:
            loop=[(1,(x,y),r,0.,tau/2),(0,(x-r,y),(x+r,y))]
            oracle.update(loop_crosses_itself=[0],loop_signed_area=[.25*tau*r*r,0.])
        elif mode==18:
            loop=[(1,(x,y),r,0.,tau/2),(0,(x-r,y),(x,y+r*1.5)),(0,(x,y+r*1.5),(x+r,y))]
            oracle.update(loop_crosses_itself=[1])
        else:
            loop=[(1,(x,y),r,0.,tau),(1,(x+r,y),r,0.,tau)]
            oracle.update(loop_crosses_itself=[1])
    else:
        degree=3 if mode<=12 else (2 if mode==13 else 4+k%6)
        points=[(x+r*j/degree,y+r*rng.uniform(-1,1)) for j in range(degree+1)]
        weights=[1.]*(degree+1)
        if degree==3:
            loop=[(2,*points)]
            u,v=(.125,.875) if mode!=11 else (.79,.18)
            trim=[blend(points,[u]*(3-j)+[v]*j) for j in range(4)]
            if mode==12:
                trim[1]=(trim[1][0],trim[1][1]+1.e-6)
            other=[(2,*trim)]
            oracle['cubic_contains']=[int(mode!=12)]
        elif degree==2:
            weights[1]=rng.uniform(.1,4.)
            loop=[(3,*points,weights[1])]
        else:
            loop=[(4,degree,points)]
        terms=[comb(degree,j)*t**j*(1-t)**(degree-j)*w for j,w in enumerate(weights)]
        oracle['segment_point']=[fsum(c*q[j] for c,q in zip(terms,points))/fsum(terms) for j in range(2)]
    return (p,direction,t,1.e-7,len(loop),loop,len(other),other),oracle


def cases(count):
    rng=Random(SEED)
    def point():
        return tuple(rng.uniform(-10.,10.) for _ in range(3))
    def matrix(c,s,dy,dz,h):
        return [(c,s,0,0),(-s*dy+h,c*dy,0,0),(0,0,dz,0),(*point(),1)]
    for i in range(count):
        k,kind=divmod(i,5)
        expected={}
        if kind==0:
            u,v=rng.uniform(-5.,5.),rng.uniform(-3.,3.)
            x,y,z=(1,0,0),(cos(v),sin(v),0),(0,0,1)
            if k%8==1:
                y=(-1,0,0)
            elif k%8==2:
                y=x
            elif k%8==3:
                y=(0,0,0)
            elif k%8==4:
                x,y=point(),point()
            elif k%8==5:
                x,y=(1,1.e-10,0),(0,-2.,1.e-12)
            else:
                expected['signed_unit_angle']=[v]
            args=x,y,z,u,v,1.e-8
        elif kind==1:
            a=rng.uniform(-3.,3.)
            dy,dz,h=[(1,1,0),(1,1,0),(-1,1,0),(2,3,0),(1,0,0),(1,1,.15),(1,1.e-11,0),(1,1,0)][k%8]
            m=matrix(cos(a),sin(a),dy,dz,h)
            n=matrix(1,0,1,1,0)
            axis=[(0,0,1),(1,0,0),point(),(0,0,0)][k%4]
            args=m,n,(-2,-5,-8),(3,7,9),point(),axis,(0,0,1),[2,-1,0,.5][k%4]
        elif kind==2:
            n=rng.randint(1,36)
            args,expected=system(rng,n,rng.randint(0,min(6,n-1)),k%19)
        elif kind==3:
            x,y=point()[:2]
            r=rng.uniform(.2,20.)
            p,q=(x,y),(x+r,y)
            u,v=(x+.8*r,y),(x+.25*r,y)
            c=point()[:2]
            if k%6==0:
                u=p
            if k%6==1:
                q=p
            if k%6==2:
                v=(v[0],y+1.e-4)
            if k%6==3:
                c=p
            points=[p,q,(x+.5*r,y),(x+.5*r,y+1.e-10),v,c]
            args=p,q,u,v,c,r,r,1.e-7,len(points),points
        else:
            args,expected=profile(rng,k)
        yield record(i,kind,args,expected)


def run(program, batch, timing=False):
    raw = subprocess.check_output([program,'--affine-time' if timing else '--affine-trial'],
                                  input=b''.join(row[-1] for row in batch))
    result = []
    for line,(i,kind,args,_,_) in zip(raw.splitlines(),batch,strict=True):
        index,ns,reuse,*fields = line.split()
        if int(index)!=i or int(ns)<0:
            raise ValueError(('index',i))
        values = {}
        for name,size in GROUPS[kind]:
            length = size or args[0]
            if size<0:
                length=-size*int(fields.pop(0))
                values[name]=list(map(float,fields[:length]))
                del fields[:length]
                continue
            if fields[0]==b'x':
                values[name]=None
                del fields[0]
            else:
                data = list(map(float,fields[:length]))
                if len(data)!=length or not all(map(isfinite,data)):
                    raise ValueError(('invalid output',i,name))
                values[name]=data
                del fields[:length]
        if fields:
            raise ValueError(('trailing output',i))
        result.append((int(ns),int(reuse),values))
    return result


def close(a,b):
    if a is None or b is None:
        return a is b
    return len(a)==len(b) and all(abs(x-y)<=1.e-9*max(1.,abs(x),abs(y)) for x,y in zip(a,b))


def tiny_turns(programs,output):
    """Check the direction actually reached after a small-scale quarter turn."""
    rows=[]
    for exponent in range(-8,0):
        for start in range(3):
            for step in (1,2):
                end=(start+step)%3
                for sign in (-1,1):
                    scale=10.**exponent
                    x=[float(i==start) for i in range(3)]
                    y=[float(i==end)*sign for i in range(3)]
                    args=([scale*t for t in x],[scale*t for t in y],(0,0,1),0.,1.,1.e-10)
                    rows.append(record(len(rows),0,args,(x,y)))
    summary={}
    for name,exe in programs:
        failures=[]
        for row,(_,_,data) in zip(rows,run(exe,rows),strict=True):
            x,y=row[3]
            turn=data['turn_between']
            if turn is None:
                failures.append(dict(id=row[0],turn=None))
                continue
            axis=turn[:3]
            angle=turn[3]
            dot=fsum(a*b for a,b in zip(x,axis))
            reached=[]
            for j in range(3):
                cross=axis[j-2]*x[j-1]-axis[j-1]*x[j-2]
                reached.append(x[j]*cos(angle)+cross*sin(angle)+axis[j]*dot*(1.-cos(angle)))
            if dist(reached,y)>1.e-12:
                failures.append(dict(id=row[0],start=row[2][0],end=row[2][1],turn=turn,reached=reached))
        summary[name]=dict(count=len(rows),failed=len(failures),examples=failures[:4])
    output.write_text(json.dumps(summary,indent=2)+'\n')
    print('quarter turns',[(k,v['failed']) for k,v in summary.items()])
    if summary['solid']['failed']:
        raise ValueError('wrong direction after quarter turn')


def audit(kind,args,result):
    if kind==4:
        area=result['loop_signed_area']
        if area is None or area[1]<0.:
            yield 'loop_signed_area'
    if kind==1:
        m=args[0]
        for key in ('inverse','inverse_unchecked'):
            inv=result[key]
            if inv is None:
                continue
            for col in range(4):
                for row in range(4):
                    x=fsum(m[j][row]*inv[col*4+j] for j in range(4))
                    if abs(x-(col==row))>1.e-9:
                        yield key
    if kind==2 and result['solve_banded'] is not None:
        n,b,_,matrix,rhs=args
        x=result['solve_banded']
        w=b*2+1
        for i,y in enumerate(rhs):
            terms=[matrix[i*w+b+j-i]*x[j] for j in range(max(i-b,0),min(n,i+b+1))]
            if abs(fsum(terms)-y)>1.e-12*max(fsum(map(abs,terms)),abs(y),1.e-300):
                yield 'solve_banded'
                break


def measure(programs,rounds):
    report={}
    rng=Random(SEED+1)
    for n,b,count in [(64,1,256),(256,3,96),(512,8,32),(1024,16,12)]:
        batch=[record(i,2,*system(rng,n,b,0)) for i in range(count)]
        samples=defaultdict(list)
        for r in range(rounds+1):
            bits = {}
            for name,exe in (programs if r%2 else programs[::-1]):
                data=run(exe,batch,True)
                for (_,_,args,expected,_),(_,_,fields) in zip(batch,data,strict=True):
                    if not close(fields['solve_banded'],expected['solve_banded']) or list(audit(2,args,fields)):
                        raise ValueError(('timed result',name,n,b))
                bits[name] = b''.join(struct.pack(f'={n}d', *fields['solve_banded']) for _,_,fields in data)
                if r:
                    samples[name].append(sum(z[0] for z in data)/(16*count))
                    if name=='solid':
                        samples['reuse'].append(sum(z[1] for z in data)/(16*count))
            if bits['solid'] != bits['smlib']:
                raise ValueError(('timed band bits', n, b, r))
        report[f'{n}x{b}']=dict(systems=count,rounds_ns=samples,median_ns={k:median(v) for k,v in samples.items()})
        print(n,b,report[f'{n}x{b}']['median_ns'])
    return report


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ['reference','candidate','smlib']:
        parser.add_argument(name)
    parser.add_argument('report',type=Path)
    parser.add_argument('--count',type=int,default=5120)
    parser.add_argument('--inputs',type=Path)
    parser.add_argument('--tiny-turns',type=Path)
    parser.add_argument('--timings',type=Path)
    parser.add_argument('--rounds',type=int,default=5)
    args=parser.parse_args()
    if args.count<5 or args.rounds<1:
        parser.error('use at least five cases and one round')
    source=iter(cases(args.count))
    stats=defaultdict(Counter)
    samples=defaultdict(list)
    if args.inputs:
        args.inputs.write_bytes(b'')
    for start in range(0,args.count,640):
        batch=[next(source) for _ in range(min(640,args.count-start))]
        if args.inputs:
            with args.inputs.open('ab') as stream:
                stream.writelines(row[-1] for row in batch)
        rust=run(args.reference,batch)
        cpp=run(args.candidate,batch)
        nv=iter(run(args.smlib,[row for row in batch if row[1]==2]))
        for row,(_,_,ref),(_,_,out) in zip(batch,rust,cpp,strict=True):
            i,kind,inputs,oracle,_=row
            errors=set(audit(kind,inputs,out))
            if kind==2:
                ref['smlib_band']=next(nv)[2]['solve_banded']
                out['smlib_band']=out['solve_banded']
            for key,x in ref.items():
                y=out[key]
                group=stats[key]
                group['cases']+=1
                if key in oracle:
                    group['oracle']+=1
                    if not close(y,oracle[key]):
                        errors.add(key)
                if key in errors:
                    group['audit_failed']+=1
                if close(x,y):
                    group['both_empty' if x is None else 'matched']+=1
                else:
                    group['difference']+=1
                if (key in errors or not close(x,y)) and len(samples[key])<4:
                    samples[key].append(dict(id=i,reference=x,candidate=y,expected=oracle.get(key)))
    report=dict(seed=SEED,count=args.count,stats=stats,differences=samples)
    args.report.write_text(json.dumps(report,indent=2,allow_nan=False)+'\n')
    print(args.count,[(k,g['difference'],g['audit_failed']) for k,g in stats.items() if g['difference'] or g['audit_failed']])
    if args.tiny_turns:
        tiny_turns([("rust",args.reference),("solid",args.candidate)],args.tiny_turns)
    if args.timings:
        timings=measure([('rust',args.reference),('solid',args.candidate),('smlib',args.smlib)],args.rounds)
        args.timings.write_text(json.dumps(timings,indent=2)+'\n')
    if samples:
        raise SystemExit(1)


if __name__=='__main__':
    main()
