import math
t=[1000]; L=[]
def ev(s, dt=0):
    t[0]+=dt; L.append(f"{t[0]} {s}")
def stroke(pts):
    for i,(x,y) in enumerate(pts): ev(f"touch {int(x)} {int(y)}", 12 if i else 60)
    ev("up", 30); t[0]+=80
def sheet_pick(color=None, size=None):
    stroke([(184,440),(184,420),(184,390),(184,350),(184,320)])
    t[0]+=300
    if color is not None:
        cx=4+(color%5)*72+36; cy=128+26+(color//5)*70+35; stroke([(cx,cy)]); t[0]+=200
    if size is not None:
        stroke([(4+size*90+45,128+168+32)]); t[0]+=200
    stroke([(184,60)]); t[0]+=400   # tap the drawing to close
def circle(cx,cy,r,n=40,turns=1):
    return [(cx+r*math.cos(2*math.pi*turns*i/n), cy+r*math.sin(2*math.pi*turns*i/n)) for i in range(n+1)]
def spiral(cx,cy,r,turns=4,n=120):
    return [(cx+r*i/n*math.cos(2*math.pi*turns*i/n), cy+r*i/n*math.sin(2*math.pi*turns*i/n)) for i in range(n+1)]
# sun
sheet_pick(3,3); stroke(spiral(285,85,38))
sheet_pick(2,1)
for k in range(10):
    a=2*math.pi*k/10; stroke([(285+52*math.cos(a),85+52*math.sin(a)),(285+70*math.cos(a),85+70*math.sin(a))])
# grass
sheet_pick(4,3); stroke([(10+i*6, 400+8*math.sin(i/2.5)) for i in range(60)])
# stem + leaf
sheet_pick(4,2); stroke([(110,395),(108,340),(105,290),(104,240),(105,215)])
stroke([(106,330),(130,312),(150,305),(135,325),(106,330)])
# petals
sheet_pick(8,3)
for k in range(6):
    a=2*math.pi*k/6; stroke(spiral(105+34*math.cos(a),185+34*math.sin(a),18,turns=3,n=60))
sheet_pick(2,3); stroke(spiral(105,185,20,turns=3,n=60))
# second flower
sheet_pick(4,2); stroke([(220,398),(222,330),(225,290)])
sheet_pick(5,3)
for k in range(5):
    a=2*math.pi*k/5-1.57; stroke(spiral(225+26*math.cos(a),265+26*math.sin(a),14,turns=3,n=50))
sheet_pick(3,3); stroke(spiral(225,265,13,turns=3,n=40))
t[0]+=500; ev("shot out/doodle.ppm")
# open the sheet and save
stroke([(184,440),(184,420),(184,390),(184,350),(184,320)]); t[0]+=600
ev("shot out/doodle-tools.ppm")
stroke([(302,128+242+36)]); t[0]+=1500
ev("exit",100)
print("\n".join(L))
