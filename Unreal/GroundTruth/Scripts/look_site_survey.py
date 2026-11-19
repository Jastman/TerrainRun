#!/usr/bin/env python3
"""Ground Truth WS7 (gt-look): generic, REPORT-ONLY terrain survey of a downloaded Cesium World Terrain raster (FOBHGT1).

Writes nothing, no Unreal, no network, no token. For each raster: the sea level is the ocean's own height (the commonest
low value; ellipsoidal, so it is about -34 m at Big Sur and +14 m at Kauai), heights are shifted so that level matches the
Milford diagnosis, and look_terrain_diag.diagnose() reports lids, one-cell drops, spikes and slopes. Then a crude coastal
suitability check for PETREL: the offshore contour 100 m from land, its longest stretch with every bend radius >= 100 m,
a 1.5 km candidate window in it, cliff steepness within 200 m, the highest land cells 300 to 1500 m and 300 to 700 m away
as radar candidates, and a straight-line visibility check (24 m mast, aircraft 25 m above the water). Not gt-radar's floor.

  python3 -B look_site_survey.py bigsur_cwt_8km_10m.fobhgt napali_cwt_8km_10m.fobhgt
(names are relative to Content/GroundTruthData/RadarFloor/real/). Needs numpy.
"""
import os
import sys, math, argparse, numpy as np, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import look_terrain_diag as L
RD=os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'Content/GroundTruthData/RadarFloor/real') + os.sep
def args_for(sea_max):
    a=argparse.Namespace(sea_max=sea_max, lid_step=5.0, lid_min_area_m2=50000.0, wall_cells=3, wall_slope=45.0, min_component_cells=25,
        simplify_m=6.0, curtain_min_m=3.0, curtain_run=3, flight_agl=40.0, north_water_lat=90.0, north_touch_cells=12, close_cells=0,
        fractions=[0.5])
    return a
def const_runs(h, base):
    n=0; cells=0
    for M in (h, h.T):
        same=(np.abs(np.diff(M,axis=1))<1e-4)&(M[:,1:]>base+5)
        for row in same:
            run=0
            for v in row:
                if v: run+=1
                else:
                    if run>=3: n+=1; cells+=run+1
                    run=0
            if run>=3: n+=1; cells+=run+1
    return n,cells
def dist_from(mask, cell):
    # chamfer distance (m) from True cells
    INF=1e9; d=np.where(mask,0.0,INF)
    R,C=d.shape; a,b=cell,cell*math.sqrt(2)
    for r in range(R):
        for c in range(C):
            v=d[r,c]
            if r: v=min(v,d[r-1,c]+a, d[r-1,c-1]+b if c else INF, d[r-1,c+1]+b if c<C-1 else INF)
            if c: v=min(v,d[r,c-1]+a)
            d[r,c]=v
    for r in range(R-1,-1,-1):
        for c in range(C-1,-1,-1):
            v=d[r,c]
            if r<R-1: v=min(v,d[r+1,c]+a, d[r+1,c+1]+b if c<C-1 else INF, d[r+1,c-1]+b if c else INF)
            if c<C-1: v=min(v,d[r,c+1]+a)
            d[r,c]=v
    return d
def analyse(name, raster, sea_override_mask=None):
    r=L.read_fobhgt(RD+raster); h0=r['h']
    low=h0[h0<h0.min()+60]
    c=collections.Counter(np.round(low,1).ravel().tolist())
    sea0=c.most_common(1)[0][0]
    # ocean cluster: values within 2 m of the mode
    near=h0[np.abs(h0-sea0)<=2.0]
    sea_level=float(np.median(near))
    r2=dict(r); r2['h']=h0-sea_level+3.7
    d=L.diagnose(r2, args_for(3.7+max(1.0, float(np.percentile(near,95)-sea_level)+0.3)))
    rep=d['report']; g=d['g']; h=d['h']
    nr,nc=const_runs(h, 3.7)
    sea=d['sea'] if sea_override_mask is None else sea_override_mask
    land=~sea
    out={'name':name,'sea_level_ellipsoidal_m':round(sea_level,2),'sea_km2':round(sea.sum()*g.cell_e*g.cell_n/1e6,2),
         'sea_spread_m':[round(float(np.percentile(h0[d['sea']],p)),2) for p in (5,50,95)],
         'lid_km2':rep['lid_km2'],'lid_components':len(rep['lid_components']),
         'slope_lid':rep['slope_median_deg_lid'],'slope_band_elsewhere':rep['slope_median_deg_same_band_elsewhere'],
         'drops_100m_to_any':rep['one_cell_drops_over_100m'],'drops_over_100m_near_mask':rep['drops_over_100m_within_3_cells_of_mask'],
         'spikes':rep['isolated_spikes_over_40m'],'spikes_near_mask':rep['spikes_within_3_cells_of_mask'],'const_runs_ge4':nr,
         'max_h_above_sea':round(float(h0.max()-sea_level),0)}
    # one-cell drops > 60 m landing on a sea cell
    drop_to_sea=0
    for ax,sh in ((0,1),(0,-1),(1,1),(1,-1)):
        nb=np.roll(h,sh,ax); nbs=np.roll(d['sea'],sh,ax)
        m_=(h-nb>60)&nbs&~d['sea']; m_[0,:]=m_[-1,:]=m_[:,0]=m_[:,-1]=False
        drop_to_sea+=int(m_.sum())
    out['one_cell_drops_over_60m_onto_sea']=drop_to_sea
    # route: sea cells at >= 100 m from land, offset contour, ordered by tracing
    dl=dist_from(land, 10.0)
    off=(dl>=100.0)&sea
    loops=L.trace_loops(off)
    best=None
    for loop in loops:
        pts=[((c-0.5)*g.cell_e, -(rr-0.5)*g.cell_n) for rr,c in loop]
        onedge=[ (rr<=1 or c<=1 or rr>=h.shape[0]-1 or c>=h.shape[1]-1) for rr,c in loop]
        # resample at 25 m with a 150 m moving-average smoothing
        P=np.array(pts); n=len(P)
        k=8
        S=np.array([P[[(i+j)%n for j in range(-k,k+1)]].mean(0) for i in range(n)])
        seg=np.r_[0,np.cumsum(np.hypot(*np.diff(S,axis=0).T))]
        tot=seg[-1]
        if tot<500: continue
        ts=np.arange(0,tot,25.0)
        X=np.interp(ts,seg,S[:,0]); Y=np.interp(ts,seg,S[:,1])
        E=np.interp(ts,seg,np.array(onedge,float))>0.01
        rad=np.full(len(ts),np.inf)
        for i in range(2,len(ts)-2):
            ax_,ay=X[i-2],Y[i-2]; bx,by=X[i],Y[i]; cx,cy=X[i+2],Y[i+2]
            A=abs((bx-ax_)*(cy-ay)-(by-ay)*(cx-ax_))/2
            if A>1e-6:
                rad[i]=math.hypot(bx-ax_,by-ay)*math.hypot(cx-bx,cy-by)*math.hypot(cx-ax_,cy-ay)/(4*A)
        ok=(rad>=100)&~E
        # longest run
        run=0;bestrun=(0,0,0)
        for i,v in enumerate(ok):
            run=run+1 if v else 0
            if run>bestrun[0]: bestrun=(run,i-run+1,i)
        L_m=bestrun[0]*25.0
        if best is None or L_m>best['len']:
            i0,i1=bestrun[1],bestrun[2]
            best={'len':L_m,'i0':i0,'i1':i1,'X':X,'Y':Y,'rad':rad,'nonedge_len':float((~E).sum()*25.0)}
    if best:
        i0,i1=best['i0'],best['i1']
        out['offshore_100m_contour_length_m (not on box edge)']=round(best['nonedge_len'])
        out['longest_stretch_bend_ge_100m_m']=round(best['len'])
        seg=slice(i0,i1+1)
        rads=best['rad'][seg]; rads=rads[np.isfinite(rads)]
        out['tightest_bend_in_stretch_m']=round(float(rads.min())) if rads.size else None
        # take a 1.5 km window centred in the stretch
        mid=(i0+i1)//2; w=30
        a,b=max(i0,mid-w),min(i1,mid+w)
        RX,RY=best['X'][a:b+1],best['Y'][a:b+1]
        to_lonlat=lambda e,nn:(g.r['west']+e/g.m_per_lon, g.r['north']+nn/g.m_per_lat)
        out['candidate_route_lonlat_start_mid_end']=[tuple(round(v,5) for v in to_lonlat(RX[0],RY[0])),tuple(round(v,5) for v in to_lonlat(RX[len(RX)//2],RY[len(RY)//2])),tuple(round(v,5) for v in to_lonlat(RX[-1],RY[-1]))]
        out['candidate_route_length_m']=round((b-a)*25.0)
        # distance of every cell to the route window
        rr_,cc_=np.mgrid[0:h.shape[0],0:h.shape[1]]
        E_=cc_*g.cell_e; N_=-rr_*g.cell_n
        dmin=np.full(h.shape,np.inf)
        for x,y in zip(RX[::2],RY[::2]):
            dmin=np.minimum(dmin,np.hypot(E_-x,N_-y))
        near=dmin<=200
        sl=d['slope']
        out['pct_cells_steeper_45_within_200m (all / land)']=(round(100*float((sl[near]>45).mean()),1), round(100*float((sl[near&land]>45).mean()),1) if (near&land).any() else None)
        # radar: highest land cell 300-1500 m from the route window
        ring=(dmin>=300)&(dmin<=1500)&land
        if ring.any():
            idx=np.argmax(np.where(ring,h0,-1e9)); rr,cc=np.unravel_index(idx,h.shape)
            out['radar_candidate']={'lon':round(g.r['west']+cc*g.dlon,5),'lat':round(g.r['north']-rr*g.dlat,5),
               'height_above_sea_m':round(float(h0[rr,cc]-sea_level),0),'distance_to_route_m':round(float(dmin[rr,cc])),
               'local_slope_deg':round(float(sl[rr,cc]),1)}
            # a lower, closer ridge: highest land cell 300-700 m
            ring2=(dmin>=300)&(dmin<=700)&land
            idx=np.argmax(np.where(ring2,h0,-1e9)); rr,cc=np.unravel_index(idx,h.shape)
            out['radar_candidate_close']={'lon':round(g.r['west']+cc*g.dlon,5),'lat':round(g.r['north']-rr*g.dlat,5),
               'height_above_sea_m':round(float(h0[rr,cc]-sea_level),0),'distance_to_route_m':round(float(dmin[rr,cc]))}
        # crude line of sight: radar antenna 24 m on each candidate, aircraft 25 m above the water along the window
        def vis(key):
            rc=out.get(key)
            if not rc: return None
            rlon,rlat=rc['lon'],rc['lat']
            ant=g.sample(h0,rlon,rlat)+24.0
            seen=0; n=0; runs=0; prev=None
            for x,y in zip(RX,RY):
                lon,lat=to_lonlat(x,y); tgt=g.sample(h0,lon,lat)+25.0
                blocked=False
                for k in range(1,120):
                    t=k/120.0
                    if g.sample(h0,rlon+t*(lon-rlon),rlat+t*(lat-rlat))>ant+t*(tgt-ant): blocked=True; break
                n+=1; seen+=0 if blocked else 1
                if prev is not None and prev!=blocked: runs+=1
                prev=blocked
            return {'exposed_fraction_at_25m':round(seen/n,2),'seen_hidden_transitions':runs}
        out['los_radar_candidate']=vis('radar_candidate'); out['los_radar_candidate_close']=vis('radar_candidate_close')
    return out
import json
if __name__ == '__main__':
    names = sys.argv[1:] or ['bigsur_cwt_8km_10m.fobhgt', 'napali_cwt_8km_10m.fobhgt', 'milford_cwt_8km_10m.fobhgt']
    for ras in names:
        print(json.dumps(analyse(ras.split('_')[0], ras), indent=1))
