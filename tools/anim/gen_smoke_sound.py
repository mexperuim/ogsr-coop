# synthesized first-person smoking sound for the kolbasa_eat hands motion (~4.7 s): lighter flick + flame,
# a drag on the cigarette while the hand is at the mouth, then a long exhale. -> snd/sigaret_smoke.wav (stereo 44.1k)
import numpy as np
from scipy.signal import butter, sosfilt
from scipy.io import wavfile
SR=44100; T=6.0; n=int(SR*T); rng=np.random.default_rng(7)
out=np.zeros(n)
def band(x,lo,hi): return sosfilt(butter(4,[lo,hi],'bandpass',fs=SR,output='sos'),x)
def env(t0,a,s,r,length=None):
    t=np.arange(n)/SR-t0; e=np.zeros(n)
    m=(t>=0)&(t<a); e[m]=t[m]/a
    m=(t>=a)&(t<a+s); e[m]=1
    m=(t>=a+s)&(t<a+s+r); e[m]=1-(t[m]-a-s)/r
    return e**1.5
noise=rng.standard_normal(n)
# lighter: wheel scrape (short rough burst), spark click, then a soft flame hiss
t=np.arange(n)/SR
scrape=band(noise,1500,7000)*env(0.55,0.01,0.06,0.04)*(1+0.8*np.sin(2*np.pi*90*t))
click=band(noise,2500,9000)*env(0.66,0.001,0.004,0.02)*2.5
flame=band(noise,200,1800)*env(0.68,0.08,0.9,0.5)*0.35
# drag: breathy inhale, rising pitch, plus faint paper crackle
inhale=band(noise,500,3500)*env(2.75,0.35,0.6,0.25)*0.55
crk=np.zeros(n)
for k in range(28):
    i=int(SR*rng.uniform(2.9,3.8)); crk[i:i+40]+=rng.standard_normal(40)*np.exp(-np.arange(40)/8)*rng.uniform(0.3,1.0)
crk=band(crk,2000,9000)*0.6
# exhale: lower, longer, fading breath
exhale=band(noise,250,2200)*env(4.05,0.15,0.5,1.3)*0.6
mix=scrape+click+flame+inhale+crk+exhale
mix=mix/np.max(np.abs(mix))*0.55
# a little width: a slightly delayed copy in the right channel
d=int(SR*0.004); R=np.concatenate([np.zeros(d),mix[:-d]])
st=np.stack([mix,0.85*mix+0.15*R],1)
wavfile.write("C:/Dev/anim_work/snd/sigaret_smoke.wav",SR,(st*32767).astype(np.int16))
print("WAV ok",T,"s")
