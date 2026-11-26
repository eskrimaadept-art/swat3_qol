# strip.py out_dir : side views of the stumble scenarios, one picture every 0.2 s
import struct, sys, matplotlib
matplotlib.use('Agg'); import matplotlib.pyplot as plt
PAR=[-1,0,1,2,3,4,5,6,7,4,9,10,11,12,13,12,15,12,17,4,19,20,21,22,23,22,25,22,27,0,29,30,31,0,33,34,35]
d=sys.argv[1]
rows=[(0,'dies'),(1,'shot in the chest'),(3,'near a box')]
fig,axes=plt.subplots(len(rows),10,figsize=(22,3*len(rows)))
for r,(sc,name) in enumerate(rows):
    raw=open('%s/s%d.bin'%(d,sc),'rb').read()
    for k,fi in enumerate(range(18,138,12)):
        f=struct.unpack_from('<111f',raw,fi*37*12); ax=axes[r][k]
        for i in range(1,37):
            p=PAR[i]; ax.plot([f[p*3+2],f[i*3+2]],[f[p*3+1],f[i*3+1]],'k',lw=1.4)
        ax.axhline(0,color='gray'); ax.set_xlim(-40,40); ax.set_ylim(-2,70); ax.set_aspect('equal')
        ax.set_title('%s %.1fs'%(name,(fi-18)/60),fontsize=8); ax.set_xticks([]); ax.set_yticks([])
plt.tight_layout(); plt.savefig('%s/stumble.png'%d,dpi=60)
