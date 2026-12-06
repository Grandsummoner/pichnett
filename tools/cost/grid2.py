from run_cost import run
# defaults of the plugin: pos .35 size .5 density .7 shape .6 pitch 0 spread .3 mix .65; only X (pos) and Y (size) move on the pad
def p(pos,size): return [pos,size,0.7,0.6,0.0,0.3,0.65]
worst=(0,None); print('final code, pad-reachable: only Position X and Size Y move (density .7, shape .6, spread .3)'); print('%5s %5s %10s %10s'%('X','Y','avg i/smp','max i/smp'))
for pos,size in [(0.5,0.0),(0.5,0.12),(0.5,0.25),(0.5,0.4),(0.5,0.5),(0.5,0.65),(0.5,0.8),(0.5,1.0),(0.0,1.0),(1.0,1.0),(0.0,0.0)]:
    n,avg,mx,mn=run(p(pos,size),1,blocks=130,measure_last=70)
    if mx>worst[0]: worst=(mx,(pos,size))
    print('%5.2f %5.2f %10.1f %10.1f'%(pos,size,avg,mx),flush=True)
print('worst block on the pad: %.1f instructions/sample at X,Y=%s'%worst)
