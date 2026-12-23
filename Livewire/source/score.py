"""16 seconds, 120 BPM. All cues are in Phoenix frame numbers."""
import numpy as np

def compose():
    sr=44100
    rng=np.random.default_rng(91)
    bus=np.zeros((sr*16,2))
    def time(d):
        return np.arange(int(sr*d))/sr
    def put(f,x,amp,pan=0):
        n=round(f*sr/24)
        y=x[:len(bus)-n]
        if len(y)==0:return
        env=np.minimum(1,np.arange(len(y))/50)*np.minimum(1,np.arange(len(y))[::-1]/420)
        bus[n:n+len(y)]+=amp*(y*env)[:,None]*np.sqrt([1-pan,1+pan])
    def osc(freq,t):
        return np.sin(np.pi*2*freq*t)
    def noise(t,k):
        a=rng.standard_normal(len(t))
        return np.convolve(a,np.ones(k)/np.sqrt(k),'same')
    def ring(f,n,amp,pan,decay=.23):
        t=time(1.8)
        hz=440*2**((n-69)/12)
        y=osc(hz,t)*np.exp(-t/decay)
        for partial,vol in [(2.003,.46),(3.017,.23),(5.04,.13)]:
            y+=vol*osc(partial*hz,t)*np.exp(-t/(decay*.44))
        put(f,y,amp,pan)
        for i in range(1,4):put(f+i*4.5,y,amp*.32**i,(-1)**i*pan)
    def gust(f,d,amp,pan):
        t=time(d)
        y=(noise(t,51)+noise(t,5)*.45)*np.sin(np.pi*t/d)**3
        put(f,y,amp,pan)
        put(f+.85,y,.63*amp,-pan)
    def kick(f,power=1):
        t=time(.52)
        y=np.sin(2*np.pi*(47*t+2.9*(1-np.exp(-t*43))))*np.exp(-t*9)
        put(f,y,power*.54)
        put(f,noise(t,2)*np.exp(-t*190),.19*power)
    def snare(f):
        t=time(.27)
        y=osc(186,t)*np.exp(-t*23)+noise(t,4)*np.exp(-t*16)
        put(f,y,.24,-.1)
        put(f+.73,noise(t,2)*np.exp(-t*21),.12,.42)
    for f in range(0,336,24):
        root=[38,38,41,43,38,38,41,36,38,38,41,43,34,36][f//24]
        if f in (48,288):continue
        for delta,length,semi in [(0,.34,0),(9,.11,12),(15,.21,0)]:
            if f<72 and delta:continue
            t=time(length)
            hz=440*2**((root+semi-69)/12)
            y=np.tanh(1.6*osc(hz,t)+.53*osc(hz*2,t)+.23*osc(hz*3.01,t))
            put(f+delta,y*np.exp(-t*3)*np.minimum(1,t*105),.177)
        kick(f,.58 if f<72 else 1)
        if f>=72:
            kick(f+15,.82)
            if f%48==24:kick(f+9,.57)
            snare(f+12)
            for i in range(8):
                t=time(.098)
                y=np.diff(noise(t,1),prepend=0)*np.exp(-t*(42 if i%2 else 72))
                put(f+3*i,y,.032 if i%2 else .052,(-1)**i*.45)
    for start in [0,72,168,240,312]:
        for j,(delay,note) in enumerate([(0,74),(6,81),(9,84),(18,77),(24,76),(33,69),(39,72)]):
            if start==312 and delay>=24:break
            ring(start+delay,note,.113,(-1)**j*.43)
    for f in [23,59,108,197,265,301]:
        ring(f,93,.09,.58,.14)
        ring(f+1.7,98,.063,.65,.19)
    for f,d,amp in [(38,.74,.073),(60,1,.124),(108,.92,.11),(132,1.6,.058),
                    (157,.81,.14),(197,.6,.11),(228,.59,.13),(244,1,.116),
                    (279,.65,.09),(300,1,.13),(326,.83,.124)]:
        gust(f,d,amp,-.78)
    for f in (72,120,168,301,312,336):
        kick(f,1.05)
        t=time(.79)
        put(f,(noise(t,26)+.4*noise(t,2))*np.exp(-7*t),.24)
    # Wire scrape, resonances, and short crackles from the contact point.
    t=time(3)
    y=noise(t,3)-.45*noise(t,25)
    put(168,y*(1+.36*osc(19,t))*np.exp(-t*.58),.068,-.25)
    for i in range(76):
        t=time(.096)
        put(168+rng.uniform(0,72),osc(rng.uniform(900,5300),t)*np.exp(-t*94),.067,rng.uniform(-.84,.3))
    for i,n in enumerate([74,77,81,84,88,89,93,96]):
        ring(302+i*1.6,n,.111,(-1)**i*.66,.43)
    for i,n in enumerate([38,50,57,65,69,76,81]):
        ring(336+i*.18,n,.18 if i<4 else .095,(i-3)*.2,.65)
    for f in [342,348,357]:kick(f,.75)
    ring(357,86,.136,.18,.32)
    bus[-15000:]*=np.linspace(1,0,15000)[:,None]
    return (np.tanh(bus*1.48)*23100).astype('<i2').tobytes()
