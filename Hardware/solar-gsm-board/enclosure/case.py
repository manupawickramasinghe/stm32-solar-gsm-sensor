"""Printed case for the solar GSM sensor board. Run: python3 case.py [output folder]
Coordinates: board mm, x to the right, Y = -(board y), z up. Everything is set by the numbers below."""
import cadquery as cq, sys, os
OUT=sys.argv[1] if len(sys.argv)>1 else '.'
BW,BH,BT=53.0,55.0,1.6           # board
WALL,FLOOR,GAPB=2.2,2.0,0.6      # walls, floor, gap round the board
CAN_D,CAN_L,CAN_GAP=18.0,40.0,4.0
CANS=[16.0,34.5]; CAN_X=7.0      # can axes (board y), can start (board x)
GLAND_ZONE=11.0; ABOVE=18.0      # room for cable glands, room above the board
Z_AXIS=FLOOR+0.3+CAN_D/2; Z_B=Z_AXIS+CAN_D/2+CAN_GAP; Z_T=Z_B+BT; Z_IN=Z_T+ABOVE
xi0,xi1,yi0,yi1=-GAPB,BW+GAPB,-GAPB,BH+GLAND_ZONE
def box(x0,x1,y0,y1,z0,z1): return cq.Workplane('XY').box(x1-x0,y1-y0,z1-z0,centered=False).translate((x0,-y1,z0))
outer=box(xi0-WALL,xi1+WALL,yi0-WALL,yi1+WALL,0,Z_IN).edges('|Z').fillet(4)
inner=box(xi0,xi1,yi0,yi1,FLOOR,Z_IN+1).edges('|Z').fillet(1.8)
base=outer.cut(inner)
# mounting ears
for y0,y1 in((yi0-WALL-9,yi0),(yi1,yi1+WALL+9)):
    ear=box(BW/2-11,BW/2+11,y0,y1,0,3.2).edges('|Z').fillet(3); base=base.union(ear.cut(inner))
for yc in(yi0-WALL-4.5,yi1+WALL+4.5): base=base.cut(cq.Workplane('XY',origin=(BW/2,-yc,-1)).slot2D(9,4.4).extrude(6))
# supercapacitor cradle
for x in(12,26,41):
    rib=box(x-1.2,x+1.2,yi0,46.5,FLOOR-.5,Z_AXIS+1.5)
    for c in CANS: rib=rib.cut(cq.Workplane('YZ',origin=(x-3,-c,Z_AXIS)).circle(CAN_D/2+.3).extrude(6)).cut(box(x-3,x+3,c-CAN_D/2-.3,c+CAN_D/2+.3,Z_AXIS,Z_AXIS+9))
    base=base.union(rib)
# board supports: (x0,x1,y0,y1); they touch the outer 1.2 mm of the board only
SUP=[(6.5,18,yi0-.2,1.2),(43.5,49.5,yi0-.2,1.2),(20.8,24.2,BH-1.2,BH+1.4),(xi0-.2,1.4,24,30),(51.6,xi1+.2,44.5,50.5)]
for s in SUP: base=base.union(box(*s,FLOOR-.5,Z_B))
# fixed lips at the y=0 edge: the board goes in tilted, this edge first
for x0,x1 in((7,16),(44,49)):
    lip=box(x0,x1,yi0-.2,1.1,Z_T+.25,Z_T+1.6); lip=lip.union(cq.Workplane('YZ',origin=(x0,0,0)).polyline([(-yi0+.2,Z_T+1.6),(-1.1,Z_T+1.6),(-yi0+.2,Z_T+3.0)]).close().extrude(x1-x0)); base=base.union(lip)
# snap hooks at the other edge
for x0,x1,o in((8,15,1.1),(37,43,.7)):
    p=[(-(BH+.25),FLOOR-.5),(-(BH+2.25),FLOOR-.5),(-(BH+2.25),Z_T+2.5),(-(BH+.45),Z_T+2.5),(-(BH-o),Z_T+1.4),(-(BH-o),Z_T+.2),(-(BH+.25),Z_T+.2)]
    base=base.union(cq.Workplane('YZ',origin=(x0,0,0)).polyline(p).close().extrude(x1-x0))
# lid screw posts (M3 x 8 self-tapping, or drill to 4.0 for heat-set inserts)
POST=[(xi0+3.6,yi1-3.6),(xi1-3.6,yi1-3.6)]
for x,y in POST:
    p=cq.Workplane('XY',origin=(x,-y,FLOOR-.5)).circle(4.0).extrude(Z_IN-FLOOR+.5).intersect(outer); p=p.union(box(*((xi0-.3,x) if x<20 else (x,xi1+.3)),y-1.5,yi1+.3,FLOOR-.5,Z_IN).intersect(outer)); base=base.union(p)
for x,y in POST: base=base.cut(cq.Workplane('XY',origin=(x,-y,Z_IN-14)).circle(1.3).extrude(20))
# holes in the cable wall: two PG7 glands and one SMA antenna socket
wy=yi1-1
GL=[(15.5,Z_T+7.2),(37.5,Z_T+7.2)]; SMA=(26.5,12.0)
for x,z in GL: base=base.cut(cq.Workplane('XZ',origin=(x,-wy,z)).circle(6.3).extrude(WALL+3))
base=base.cut(cq.Workplane('XZ',origin=(SMA[0],-wy,SMA[1])).circle(3.25).extrude(WALL+3))
# two spare gland holes lower down, closed by a 0.6 mm skin: cut out only if needed
KO=[(11.5,12.0),(41.5,12.0)]
for x,z in KO: base=base.cut(cq.Workplane('XZ',origin=(x,-(yi1-1),z)).circle(6.3).extrude(WALL+1-.6))
# slots for the lid tongues
for x in(12,41): base=base.cut(box(x-4.2,x+4.2,yi0-1.5,yi0+.2,Z_IN-4.4,Z_IN-2.0))
# lid (the corners of its rim are rounded like the inside of the base, or the lid would not go down)
SK=1.6
lid=box(xi0-WALL-SK-.3,xi1+WALL+SK+.3,yi0-WALL-SK-.3,yi1+WALL+SK+.3,Z_IN-4,Z_IN+2.4).edges('|Z').fillet(5.6).faces('>Z').edges().fillet(1.2)
lid=lid.cut(box(xi0-WALL-.3,xi1+WALL+.3,yi0-WALL-.3,yi1+WALL+.3,Z_IN-5,Z_IN).edges('|Z').fillet(4.2))
rim=box(xi0+.25,xi1-.25,yi0+.25,yi1-9.5,Z_IN-4.6,Z_IN+.2).edges('|Z and >Y').fillet(1.8).cut(box(xi0+1.85,xi1-1.85,yi0+1.85,yi1-11,Z_IN-6,Z_IN+.1))
for x in(12,41): rim=rim.union(box(x-3.9,x+3.9,yi0-1.1,yi0+.5,Z_IN-4.1,Z_IN-2.4))
lid=lid.union(rim)
for x,y in POST: lid=lid.cut(cq.Workplane('XY',origin=(x,-y,Z_IN-1)).circle(1.7).extrude(5)).cut(cq.Workplane('XY',origin=(x,-y,Z_IN+1.0)).circle(3.1).extrude(3))
if __name__=='__main__':
    os.makedirs(OUT,exist_ok=True)
    for s,n in((base,'case-base'),(lid,'case-lid')):
        v=s.val() if len(s.vals())==1 else cq.Compound.makeCompound(s.vals()); print(n,'solids',len(s.solids().vals()),'valid',all(q.isValid() for q in s.solids().vals()),'box',[round(k,1) for k in(s.val().BoundingBox().xlen,s.val().BoundingBox().ylen,s.val().BoundingBox().zlen)])
        t=s if n=='case-base' else s.rotate((0,0,0),(1,0,0),180)
        t=t.translate((0,0,-min(q.BoundingBox().zmin for q in t.vals())))
        cq.exporters.export(t,f'{OUT}/{n}.stl',tolerance=.03,angularTolerance=.15); cq.exporters.export(s,f'{OUT}/{n}.step')
    print('board bottom z',Z_B,'inner height',Z_IN)
