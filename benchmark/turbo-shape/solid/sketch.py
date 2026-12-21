"""Check SolidCore planar operations and time strictly matched geometric cases."""

import argparse
from collections import Counter, defaultdict
import json
from math import atan2, cos, sin, pi, tau, hypot, dist, isfinite, sqrt
from pathlib import Path
import random
from statistics import median
import subprocess

SEED = 734225
GROUPS = [
    [('unit_between', 2), ('left_normal_between', 2), ('tangent_arc_centre', 3),
     ('bisector_centre', 2), ('is_square_to_radius', 1), ('on_line', 1),
     ('circumcentre', 2), ('three_point_circle', 4), ('arc_third_point', 2),
     ('distance', 1), ('left_side_along_line', 1), ('left_side_inside_circle', 1),
     ('shorter_piece_middle', 2), ('joint_turn', 1)],
    [('circle_points', 9), ('arc_circle_points', 9), ('same_plane', 1),
     ('plane_normal', 3), ('plane_point', 3)],
    [('inside_corner_arcs', 0), ('is_open', 1)],
    [('reach_through_box', 1), ('reach_through_rounds', 1)],
    [('path_runs_inside', 1)], [('lines_on_circle', 3)]
]


def vector(a):
    return (cos(a), sin(a))


def offset(c, d, r=1.):
    return tuple(x+r*y for x, y in zip(c, d))


def square(c, w, h):
    return [(c[0]+i*w, c[1]+j*h) for i, j in [(-1,-1), (1,-1), (1,1), (-1,1)]]


def arcs(rng, i):
    c = (rng.uniform(-25., 25.), rng.uniform(-25., 25.))
    r, phi = 10.**rng.uniform(-2., 2.), rng.uniform(-3., 3.)
    a = offset(c, vector(phi), r)
    b = offset(c, vector(phi+rng.uniform(.01, tau-.01)), r)
    t = offset(c, vector(phi+rng.uniform(.01, tau-.01)), r)
    h = offset(c, vector(phi+rng.uniform(-pi, pi)), 2*r)
    u, theta = vector(phi+pi/2), rng.uniform(.001, tau-.001)
    tol = 1.e-8
    mode = (i//15) % 4
    kind = i % 15
    s = r
    if kind == 0:
        b = a
    elif kind == 1:
        t, h = b, a
    elif kind == 2:
        t, h = a, b
    elif kind == 3:
        t, theta = c, -theta
    elif kind == 4:
        t, s = c, r+.01
    elif kind == 5:
        b = offset(a, u, r)
    elif kind == 6:
        h = offset(a, u, r)
    elif kind == 7:
        b = offset(a, u, 1.e-11)
    elif kind == 8:
        theta = 0.
    elif kind == 9:
        u = (0., 0.)
    elif kind == 10:
        r = .1*dist(a, b)
    elif kind == 11:
        c = b
    elif kind == 12:
        t, tol = c, -1.
    elif kind == 13:
        a, b, t, h = (0., 0.), (2., 0.), (1., 1.), (1., 0.)
        r = 1.
    expected={}
    if kind == 9:
        expected['is_square_to_radius'] = [False]
    if kind in (1,2):
        expected['left_side_along_line'] = [kind==2]
        expected['circumcentre'] = None
    if kind in (3,4):
        expected['left_side_inside_circle'] = [False] if kind==3 else None
    return [a,b,t,h,u,c,r,s,theta,tol,mode], expected


def frames(rng, i):
    a, b = rng.uniform(-pi,pi), rng.uniform(-pi,pi)
    x = (cos(a), sin(a), 0.)
    y = (-sin(a)*cos(b), cos(a)*cos(b), sin(b))
    n = (sin(a)*sin(b), -cos(a)*sin(b), cos(b))
    o = tuple(rng.uniform(-100.,100.) for _ in range(3))
    d = (0., 0., .0001, .0000001, 0.)[i%5]
    second = (offset(o,n,d), x, n if i%5 == 4 else tuple(-v for v in y) if i%5 == 1 else y)
    c = (rng.uniform(-5.,5.),rng.uniform(-5.,5.))
    p = offset(c, vector(a), rng.uniform(.1,10.))
    return [(o,x,y),second,c,p,rng.uniform(.01,25.),b], dict(same_plane=[i%5 in (0,1,3)], plane_normal=n)


def corners(rng, i):
    w, h = rng.uniform(.1, 20.), rng.uniform(.1, 20.)
    kind = i % 8
    pts = [(0.,0.),(w,0.),(w,h)]
    if kind == 0:
        pts.extend([(w*.5,h*.25)])
    pts.append((0.,h))
    if i//8 % 2:
        pts.reverse()
    segs = []
    for j, (a,b) in enumerate(zip(pts, pts[1:]+pts[:1])):
        if j or kind in (0,1):
            segs.append([0,a,b])
        elif kind in (2,3,4):
            sign = -1 if kind == 2 else 1
            radius = dist(a,b)*.5*(-1 if kind == 4 else 1)
            mid = tuple((v+u)*.5 for v,u in zip(a,b))
            segs.append([1,mid,radius,pi if radius>0. else 0.,sign*pi])
        elif kind == 5:
            segs.append([2,a,a,b,b])
        elif kind == 6:
            segs.append([3,a,a,b,.5])
        else:
            segs.append([4,a,a,b,b,b])
    inward = kind in (2,3,4) and ((kind!=3) != bool(i//8 % 2))
    return [len(segs), segs], dict(inside_corner_arcs=[inward]+[False]*(len(segs)-1),
                                    is_open=[inward or kind==0])


def bars(rng, i):
    end = (0.,0.,0.)
    a = rng.uniform(.01,pi*.5-.01)
    c,s = vector(a)
    side = (-s,c,0.)
    d = (c,s,0.)
    w, h = rng.uniform(.5,10.),rng.uniform(.5,10.)
    rect = [(x,y,0.) for x,y in square(end,w,h)]
    sections = []
    kind = i%10
    for _ in range(0 if kind==0 else 1+i%4):
        off = rng.uniform(-.1,.1)
        size = rng.uniform(.2,1.)
        sections.append([offset((0.,0.,z),side,k+off) for k,z in square(end,size,size)])
    r = rng.uniform(1.,5.)
    rounds = [((0.,0.,-5.),(0.,0.,5.),r)]
    most = 50.
    expect = None
    if kind == 0:
        expect = dict(reach_through_box=[min(w/c,h/s)],reach_through_rounds=[r])
    elif kind == 1:
        d = (0.,0.,1.)
        expect = dict(reach_through_box=None, reach_through_rounds=[0.])
    elif kind == 2:
        d = end
        expect = dict(reach_through_box=None, reach_through_rounds=None)
    elif kind == 3:
        most = .01
        expect = dict(reach_through_rounds=[most])
    elif kind == 4:
        rounds = [((50.,0.,0.),(50.,0.,1.),r)]
        expect = dict(reach_through_rounds=[0.])
    elif kind == 5:
        rect[1] = rect[0]
        expect = dict(reach_through_box=None)
    elif kind == 6:
        most = -1.
        expect = dict(reach_through_rounds=None)
    elif kind == 7:
        rounds = []
        expect = dict(reach_through_rounds=[0.])
    elif kind == 8:
        d = (1.,0.,0.)
        sections = []
    else:
        rounds.extend([((-.1,-.3,-1.),(.1,.3,1.),r+1.), ((0.,-5.,0.),(0.,5.,0.),r+.5)])
    return [end,d,most,rect,len(sections),sections,len(rounds),rounds],expect


def paths(rng, i):
    r = rng.uniform(3.,11.)
    z = (0.,0.)
    box = square(z,r,r)
    hole = square(z,r*.65,r*.65)
    island = square(z,r*.25,r*.25)
    regions = [[box,hole],[island]]
    margin = r*1.e-4
    kind = i%14
    x = rng.uniform(-.2,.2)*r
    cases = [
        ([z], True), ([(x,.5*r)],False), ([(x,r)],False),
        ([(x,1.5*r),(x,-1.5*r)],True), (box+[box[0]],False),
        ([(r*1.1,r*.9),(r*.9,r*1.1)],False), ([(x,r*.4),(x,r*.6)],False),
        ([(x,r*.9),(x,r*.7)], True), ([],False), ([(x,r*1.5)]*2,False)]
    if kind < len(cases):
        path,expected = cases[kind]
    elif kind < 13:
        width = margin*.1
        regions = [[square(z,width,r)]]
        path = [[(-r,x),(r,x)], [(-r,x),z,(r,x),(-r,x)], [z,(r,x),(r,r*2),(-r,r*2),(-r,x),z]][kind-10]
        expected = True
    else:
        path=[(rng.uniform(-2.,2.)*r,rng.uniform(-2.,2.)*r) for _ in range(2+i%5)]
        expected=None
    if i % 3 == 2:
        # Offset regular polygons force the heap path without affecting the box queries.
        for j in range(1+i%4):
            regions.append([[offset(((5.+j)*r,0.),vector(tau*k/29.),.2*r) for k in range(29)]])
    loops = [[len(q), [[len(p),p] for p in q]] for q in regions]
    return [margin,len(path),path,len(loops),loops],None if expected is None else dict(path_runs_inside=[expected])


def chords(rng, i):
    count = rng.choice((8,12,18,32,48,64))
    radius, phi = rng.uniform(.1,15.), rng.uniform(-pi,pi)
    c = (rng.uniform(-10.,10.),rng.uniform(-10.,10.))
    kind = i%7
    pts = [offset(c,vector(phi+tau*j/count),radius) for j in range(count)]
    if kind == 0:
        pts[2]=offset(c,vector(phi),radius*1.2)
    elif kind == 1:
        pts=pts[:2]
    elif kind == 2:
        pts=pts[::count//4]
    elif kind == 3:
        pts.reverse()
    lines = list(zip(pts,pts[1:]+pts[:1]))
    if kind == 4:
        rng.shuffle(lines)
    if kind == 5:
        lines=lines[:5]
    return [1.e-8,len(lines),lines],dict(lines_on_circle=None if kind<3 else [*c,radius])


def flat(values):
    for v in values:
        if isinstance(v,(list,tuple)):
            yield from flat(v)
        else:
            yield str(v)


def extrema(count):
    """Make the farthest box and cylinder exits occur strictly inside a section edge."""
    rng = random.Random(SEED+1)
    for i in range(count):
        a,b = rng.uniform(-pi,pi),rng.uniform(-pi,pi)
        u = (cos(a),sin(a),0.)
        v = (-sin(a)*cos(b),cos(a)*cos(b),sin(b))
        axis = (sin(a)*sin(b),-cos(a)*sin(b),cos(b))
        ray = tuple((x+y)/sqrt(2.) for x,y in zip(u,v))
        side = tuple((y-x)/sqrt(2.) for x,y in zip(u,v))
        origin = tuple(rng.uniform(-100.,100.) for _ in range(3))
        w,r = rng.uniform(.5,10.),rng.uniform(.5,10.)
        width = min(w,r)*.4
        shift = width*rng.uniform(.17,.83)
        end = offset(origin,side,shift)
        at = lambda x,y: offset(offset(origin,u,x),v,y)
        box = [at(x,y) for x,y in square((0.,0.),w,w)]
        rect = [offset(offset(end,side,x),axis,y) for x,y in square((0.,0.),width,r)]
        bar = [offset(origin,axis,-2*r),offset(origin,axis,2*r),r]
        limit = rng.uniform(.25,1.)*min(w,r) if i%5==0 else 20.
        args = [end,ray,limit,box,1,rect,1,bar]
        oracle = dict(reach_through_box=[sqrt(2.)*w],reach_through_rounds=[min(r,limit)])
        yield i,3,args,oracle,(' '.join(flat([i,3,args]))+'\n').encode()


def cases(count):
    rng = random.Random(SEED)
    for i in range(count):
        j,kind = divmod(i,6)
        args,oracle = (arcs,frames,corners,bars,paths,chords)[kind](rng,j)
        row = (' '.join(flat([i,kind,args]))+'\n').encode()
        yield i,kind,args,oracle or {},row


def run(program, batch, timing=False):
    raw = subprocess.check_output([program,'--sketch-time' if timing else '--sketch-trial'],
                                  input=b''.join(row[-1] for row in batch))
    result = []
    for line,(i,kind,args,_,_) in zip(raw.splitlines(),batch,strict=True):
        index,ns,*fields = line.split()
        if int(index)!=i or int(ns)<0:
            raise ValueError(('index',i))
        values = {}
        for name,size in GROUPS[kind]:
            length = size or args[0]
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
        result.append((int(ns),values))
    return result


def close(a,b):
    if a is None or b is None:
        return a is b
    return len(a)==len(b) and all(abs(x-y)<=1.e-9*max(1.,abs(x),abs(y)) for x,y in zip(a,b))


def check_geometry(kind,args,data):
    """Independent circle incidences and signed turn checks for well-conditioned picks."""
    errors = set()
    if kind == 0:
        a,b,t,h,u,c,r,_,theta,_,mode = args
        if dist(a,b)>1.e-9:
            dx,dy=(b[0]-a[0])/dist(a,b),(b[1]-a[1])/dist(a,b)
            if not close(data['unit_between'], [dx,dy]):
                errors.add('unit_between')
            if not close(data['left_normal_between'], [-dy,dx]):
                errors.add('left_normal_between')
            if hypot(*u)>0. and not close(data['joint_turn'], [atan2(abs(dx*u[1]-dy*u[0]),dx*u[0]+dy*u[1])]):
                errors.add('joint_turn')
        if not close(data['distance'],[dist(a,b)]):
            errors.add('distance')
        for key in ('unit_between','left_normal_between'):
            d=data[key]
            if d and not close([hypot(*d)],[1.]):
                errors.add(key)
        for key in ('circumcentre','three_point_circle','tangent_arc_centre','bisector_centre'):
            value=data[key]
            if not value:
                continue
            center=value[:2]
            radius=dist(a,center)
            if abs(radius-dist(b,center))>1.e-8*max(1.,radius):
                errors.add(key)
            if key in ('three_point_circle','circumcentre') and abs(radius-dist(t,center))>1.e-8*max(1.,radius):
                errors.add(key)
            if key=='tangent_arc_centre' and abs(sum((v-z)*w for v,z,w in zip(center,a,u)))>1.e-8*max(1.,radius):
                errors.add(key)
        p=data['arc_third_point']
        if p and abs(dist(p,a)-dist(p,b))>1.e-8*max(1.,dist(p,a)):
            errors.add('arc_third_point')
        if p and mode&2:
            if not close([dist(p,a)], [.5*dist(a,b)/cos(theta/4.)]):
                errors.add('arc_third_point')
        if p and mode==1:
            sag=dist(p,tuple(.5*(v+w) for v,w in zip(a,b)))
            if not close([sag*(2.*r-sag)],[.25*dist(a,b)**2]):
                errors.add('arc_third_point')
        middle=data['shorter_piece_middle']
        if middle and not close([dist(c,middle)],[r]):
            errors.add('shorter_piece_middle')
    if kind == 1:
        center=args[0][0]
        for key in ('circle_points','arc_circle_points'):
            v=data[key]
            points=[v[k:k+3] for k in (0,3,6)]
            radius=args[4] if key=='circle_points' else dist(args[2],args[3])
            for j,p in enumerate(points):
                if not close([dist(p,points[j-1])],[sqrt(3.)*radius]):
                    errors.add(key)
                if key=='circle_points' and not close([dist(p,center)],[radius]):
                    errors.add(key)
    return errors


def measure(programs, selected, rounds):
    result={}
    for kind,rows in sorted(selected.items()):
        key=GROUPS[kind][-1][0]
        batches=[[],[]]
        expected=None
        for r in range(rounds+1):
            for j in [r%2,1-r%2]:
                values=run(programs[j],rows,True)
                records=[d for _,d in values]
                if expected is None:
                    expected=records
                for a,b in zip(expected,records,strict=True):
                    if not all(close(a[name],b[name]) for name in a):
                        raise ValueError(('timed result changed',key))
                if r:
                    batches[j].append(round(sum(ns for ns,_ in values)/(16*len(rows)),3))
        med=[median(v) for v in batches]
        result[key]=dict(cases=len(rows),calls=16*len(rows),reference_ns=batches[0],candidate_ns=batches[1],
                         medians_ns=med,speedup=round(med[0]/med[1],4))
    return result


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference')
    parser.add_argument('candidate')
    parser.add_argument('report',type=Path)
    parser.add_argument('--count',type=int,default=6144)
    parser.add_argument('--extrema',action='store_true')
    parser.add_argument('--inputs',type=Path)
    parser.add_argument('--timings',type=Path)
    parser.add_argument('--rounds',type=int,default=5)
    args=parser.parse_args()
    if args.count<6 or args.rounds<1:
        parser.error('use at least six cases and one round')
    programs=[args.reference,args.candidate]
    stats=defaultdict(Counter)
    differences=defaultdict(list)
    selected=defaultdict(list)
    source=iter(extrema(args.count) if args.extrema else cases(args.count))
    if args.inputs:
        args.inputs.write_bytes(b'')
    total=0
    for start in range(0,args.count,768):
        batch=[next(source) for _ in range(min(args.count-start,768))]
        if args.inputs:
            with args.inputs.open('ab') as file:
                file.writelines(row[-1] for row in batch)
        left,right=[run(p,batch) for p in programs]
        for row,(_,a),(_,b) in zip(batch,left,right,strict=True):
            i,kind,inputs,oracle,_=row
            bad=False
            failures=check_geometry(kind,inputs,b)
            for name,x in a.items():
                y=b[name]
                total+=1
                group=stats[name]
                group['cases']+=1
                failed=not close(x,y)
                if failed:
                    group['difference']+=1
                    if name=='is_square_to_radius' and inputs[4]==(0.,0.) and x==[1.] and y==[0.]:
                        group['zero_direction']+=1
                elif x is None:
                    group['both_empty']+=1
                else:
                    group['matched']+=1
                if name in oracle:
                    group['oracle']+=1
                    if not close(oracle[name],y):
                        failures.add(name)
                if name in failures:
                    group['audit_failed']+=1
                if failed or name in failures:
                    bad=True
                    if len(differences[name])<6:
                        differences[name].append(dict(id=i,reference=x,candidate=y,expected=oracle.get(name)))
            if not bad and kind in (3,4,5) and i<6144 and b[GROUPS[kind][-1][0]] is not None:
                if kind != 3 or b['reach_through_rounds'][0] > 0.:
                    selected[kind].append(row)
    report=dict(seed=SEED+int(args.extrema),count=args.count,comparisons=total,stats=stats,differences=differences)
    args.report.write_text(json.dumps(report,indent=2)+'\n')
    print(total,'comparisons',[(name,d['difference'],d['audit_failed']) for name,d in stats.items()
                               if d['difference'] or d['audit_failed']],flush=True)
    if args.timings:
        perf=measure(programs,selected,args.rounds)
        args.timings.write_text(json.dumps(perf,indent=2)+'\n')
        print(perf)
    return int(bool(differences))


if __name__=='__main__':
    raise SystemExit(main())
