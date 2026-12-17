import numpy as np
def to_lin(c):
    c=np.clip(c,0,1); return np.where(c<=0.04045,c/12.92,((c+0.055)/1.055)**2.4)
def to_gam(c):
    c=np.clip(c,0,1); return np.where(c<=0.0031308,c*12.92,1.055*np.power(c,1/2.4)-0.055)
def lum(c): return 0.3*c[...,0]+0.59*c[...,1]+0.11*c[...,2]
def clipc(c):
    l=lum(c)[...,None]; n=c.min(-1,keepdims=True); x=c.max(-1,keepdims=True)
    c=np.where(n<0,l+(c-l)*l/np.maximum(l-n,1e-9),c)
    c=np.where(x>1,l+(c-l)*(1-l)/np.maximum(x-l,1e-9),c)
    return c
def setlum(c,l): return clipc(c+(l-lum(c))[...,None])
def sat(c): return c.max(-1)-c.min(-1)
def setsat(c,s):
    mn=c.min(-1,keepdims=True); mx=c.max(-1,keepdims=True); r=mx-mn
    return np.where(r>0,(c-mn)*s[...,None]/np.where(r>0,r,1),0)
def hard(cb,cs): return np.where(cs<=.5,cb*2*cs,cb+(2*cs-1)-cb*(2*cs-1))
def dodge(cb,cs): return np.where(cb<=0,0,np.where(cs>=1,1,np.minimum(1,cb/np.maximum(1-cs,1e-9))))
def burn(cb,cs): return np.where(cb>=1,1,np.where(cs<=0,0,1-np.minimum(1,(1-cb)/np.maximum(cs,1e-9))))
def soft(cb,cs):
    d=np.where(cb<=.25,((16*cb-12)*cb+4)*cb,np.sqrt(cb))
    return np.where(cs<=.5,cb-(1-2*cs)*cb*(1-cb),cb+(2*cs-1)*(d-cb))
FUN={
 "overlay":lambda cb,cs:hard(cs,cb),
 "soft_light":soft,
 "hard_light":hard,
 "vivid_light":lambda cb,cs:np.where(cs<.5,burn(cb,2*cs),dodge(cb,2*(cs-.5))),
 "linear_light":lambda cb,cs:np.clip(cb+2*cs-1,0,1),
 "pin_light":lambda cb,cs:np.where(cs<.5,np.minimum(cb,2*cs),np.maximum(cb,2*cs-1)),
 "hard_mix":lambda cb,cs:(cb+cs>=1).astype(float),
 "difference":lambda cb,cs:np.abs(cb-cs),
 "exclusion":lambda cb,cs:cb+cs-2*cb*cs,
 "color_dodge":dodge,"color_burn":burn,
 "linear_burn":lambda cb,cs:np.clip(cb+cs-1,0,1),
 "divide":lambda cb,cs:np.clip(cb/np.maximum(cs,1e-5),0,1),
 "hue":lambda cb,cs:setlum(setsat(cs,sat(cb)),lum(cb)),
 "saturation":lambda cb,cs:setlum(setsat(cb,sat(cs)),lum(cb)),
 "color":lambda cb,cs:setlum(cs,lum(cb)),
 "luminosity":lambda cb,cs:setlum(cb,lum(cs)),
}
def smooth(lo,hi,x):
    t=np.clip((x-lo)/np.maximum(hi-lo,1e-9),0,1); return t*t*(3-2*t)
def composite(mode,Ag,As_,Bg,Bs_,thr=0.5,soft_=0.1,gamma=True):
    """A backdrop, B layer: straight gamma colour (0..1) + straight alpha. Returns premultiplied LINEAR rgb and alpha."""
    ab=As_[...,None]; as_=Bs_[...,None]
    lb=to_lin(Ag); ls=to_lin(Bg)
    pb=lb*ab; ps=ls*as_
    if mode=="stencil": return pb*as_, ab*as_
    if mode=="silhouette": return pb*(1-as_), ab*(1-as_)
    eb=Ag if gamma else lb; es=Bg if gamma else ls
    if mode=="luma_mask": return pb*(lum(es)[...,None]*as_), ab*(lum(es)[...,None]*as_)
    if mode in("luma_key","luma_key_inverse"):
        k=smooth(thr-soft_/2,thr+soft_/2,lum(Bg))[...,None]
        if mode=="luma_key_inverse": k=1-k
        return ps*k+pb*(1-as_*k), as_*k+ab*(1-as_*k)
    r=FUN[mode](eb,es) if mode!="normal" else es
    rl=to_lin(r) if gamma else r
    return ps*(1-ab)+pb*(1-as_)+as_*ab*rl, as_+ab-as_*ab
