# Compare the exact per-sample envelope (Beads) with the plugin's control-rate envelope (16-frame segments), same math as pichnett.c
import random, math
SR=48000.0; STRIDE=16
def setup(duration, shape):
    sustain=max(1-3*shape,0.0); sh=(shape-1/3)*1.5
    if sh<0: sh=0.0
    elif sh<0.5: sh=sh**3*4
    attack=sh; release=(1-attack)*(1-sustain)
    min_attack=0.0005*SR; min_release=0.010*SR
    a=max(duration*attack,min_attack*(1+3*sustain)); s=max(duration*sustain,2.0); r=max(duration*release,min_release)
    return [1/a,1/s,1/r], (2*attack if attack<0.5 else 2-2*attack)
def val(stage,phase,smooth):
    if stage==1: return 1.0
    t=phase if stage==0 else 1-phase
    base=t if stage==0 else (t*t)*(t*t)
    return base+(t*t*(3-2*t)-base)*smooth
def exact(inc,smooth):
    out=[];stage=0;phase=0.0
    while stage<3:
        out.append(val(stage,phase,smooth)); phase+=inc[stage]
        if phase>=1:
            carry=(phase-1)/inc[stage]; stage+=1; phase=carry*inc[stage] if stage<3 else 0
    return out
def ctrl(inc,smooth):
    out=[];stage=0;phase=0.0;env=0.0;last=False
    while True:
        if last: break
        i=inc[stage]; to_end=(1-phase)/i
        if to_end<=STRIDE:
            step=min(int(to_end)+1,STRIDE)
            if stage==2: last=True; target=0.0
            else: stage+=1; target=1.0
            phase=0.0
        else:
            step=STRIDE; phase+=step*i; target=val(stage,phase,smooth)
        d=(target-env)/step
        for _ in range(step): env+=d; out.append(env)
    return out
random.seed(3); worst=0; worst_len=0; worst_case=None; n=0
for _ in range(3000):
    shape=random.random(); dur=math.exp(random.uniform(math.log(0.0078*SR*0.6*0+30),math.log(0.6*SR)))
    inc,sm=setup(dur,shape); e=exact(inc,sm); c=ctrl(inc,sm)
    L=max(len(e),len(c)); e+= [0]*(L-len(e)); c+=[0]*(L-len(c))
    err=max(abs(a-b) for a,b in zip(e,c)); n+=1
    en_e=sum(x*x for x in e); en_c=sum(x*x for x in c)
    if err>worst: worst=err; worst_case=(round(shape,3),round(dur),round(en_c/en_e,3),len(e),len(c))
    worst_len=max(worst_len,abs(len(e)-len(c)))
    assert all(-1e-6<=x<=1.0001 for x in c), 'envelope out of range'
print('%d random grains: max |exact - control-rate| = %.3f of full scale; worst case (shape, duration, energy ratio, len exact, len ctrl) = %s; max length difference = %d frames'%(n,worst,worst_case,worst_len))
