import sys, os, numpy as np
from PIL import Image
D=sys.argv[1]; OUT=sys.argv[2]
names={0:'old',1:'A (mip)',2:'B (edges)',3:'A+B'}
def load(c,k):
    a=np.fromfile(f'{D}/c{c}_{k:03d}.raw',dtype='<u2').reshape(240,320)
    r=((a>>11)&31)*255/31; g=((a>>5)&63)*255/63; b=(a&31)*255/31
    return np.stack([r,g,b],-1)
regions={'left x<92':(0,92),'right x>=228':(228,320),'center':(92,228)}
frames={c:np.array([load(c,k) for k in range(64)]) for c in range(4)}
print('second temporal difference, mean per frame, sum |f[k+1]-2f[k]+f[k-1]| / 1000')
for c in range(4):
    f=frames[c]; d2=np.abs(f[2:]-2*f[1:-1]+f[:-2])
    print(f'{names[c]:10s}', '  '.join(f'{n}: {d2[:,:,a:b].sum()/len(d2)/1000:8.1f}' for n,(a,b) in regions.items()))
# check: center region of frame identical between configs where center flat? report
os.makedirs(OUT,exist_ok=True)
for c in range(4):
    ims=[Image.fromarray(frames[c][k].astype(np.uint8)) for k in range(64)]
    big=[im.resize((640,480),Image.NEAREST) for im in ims]
    big[0].save(f'{OUT}/anim_c{c}.gif',save_all=True,append_images=big[1:],duration=60,loop=0)
# side-by-side crops of right side, frames 20..23, zoom 3
rows=[]
for c in range(4):
    row=np.concatenate([frames[c][k][20:200,228:320] for k in (20,21,22,23)],1)
    rows.append(row)
sheet=Image.fromarray(np.concatenate(rows,0).astype(np.uint8))
sheet=sheet.resize((sheet.width*2,sheet.height*2),Image.NEAREST)
sheet.save(f'{OUT}/right_crops.png')
Image.fromarray(np.concatenate([frames[0][32],frames[3][32]],1).astype(np.uint8)).save(f'{OUT}/frame32_old_vs_AB.png')
