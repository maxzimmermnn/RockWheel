import sys, random
from PIL import Image
out = sys.argv[1]
random.seed(1)
def img(w,h,mode):
    im = Image.new('RGB',(w,h))
    px = im.load()
    for y in range(h):
        for x in range(w):
            px[x,y] = ((x*7+y*3)%256, (x*x+y)%256, (y*5 ^ x)%256)
    return im.convert(mode)
n=0
for (w,h) in [(48,64),(100,100),(130,90),(300,300),(500,333),(800,800)]:
    for mode in ['RGB','L']:
        for ss in ([0,1,2] if mode=='RGB' else [0]):
            for q in [50,90]:
                im = img(w,h,mode)
                im.save(f"{out}/p_{w}x{h}_{mode}_s{ss}_q{q}.jpg", progressive=True, quality=q, subsampling=ss) if mode=='RGB' else im.save(f"{out}/p_{w}x{h}_{mode}_q{q}.jpg", progressive=True, quality=q)
                n+=1
print(n)
