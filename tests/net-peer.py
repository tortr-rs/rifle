# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 The Chamesle Project
# the access point's side of a wpa2 handshake, honest and not, against net's. python3.12 -I tests/net-peer.py
import hashlib,hmac,os,socket,struct,subprocess,sys
here=os.path.dirname(os.path.abspath(__file__)); exe=sys.argv[1]
SB=[0]*256
def _():
    p=q=1
    while 1:
        p=p^(p<<1)&255^(0x1b if p&128 else 0); q^=q<<1; q^=q<<2; q^=q<<4; q&=255
        if q&128: q^=9
        x=q^(q<<1|q>>7)&255^(q<<2|q>>6)&255^(q<<3|q>>5)&255^(q<<4|q>>4)&255
        SB[p]=x^0x63
        if p==1: break
    SB[0]=0x63
_()
def aes(key,b):
    w=[list(key[i:i+4]) for i in range(0,16,4)]; rc=1
    for i in range(4,44):
        t=w[i-1][:]
        if i%4==0: t=[SB[x] for x in t[1:]+t[:1]]; t[0]^=rc; rc=rc<<1^(0x11b if rc&128 else 0)
        w.append([a^c for a,c in zip(w[i-4],t)])
    rk=[sum(w[4*r:4*r+4],[]) for r in range(11)]; s=[a^c for a,c in zip(b,rk[0])]; x2=lambda a:a<<1&255^(0x1b if a&128 else 0)
    for r in range(1,11):
        s=[SB[x] for x in s]; s=[s[(i+4*(i%4))%16] for i in range(16)]
        if r<10:
            o=[]
            for c in range(0,16,4):
                a=s[c:c+4]; t=a[0]^a[1]^a[2]^a[3]; o+=[a[i]^t^x2(a[i]^a[(i+1)%4]) for i in range(4)]
            s=o
        s=[a^c for a,c in zip(s,rk[r])]
    return bytes(s)
def wrap(k,p):
    a=b'\xa6'*8; r=[p[i:i+8] for i in range(0,len(p),8)]
    for j in range(6):
        for i in range(len(r)):
            b=aes(k,a+r[i]); a=(int.from_bytes(b[:8],'big')^(len(r)*j+i+1)).to_bytes(8,'big'); r[i]=b[8:]
    return a+b''.join(r)
assert wrap(bytes(range(16)),bytes.fromhex('00112233445566778899aabbccddeeff')).hex()=='1fa68b0a8112b447aef34bd8fb5a7b829d3e862371d2cfe5'
STA=b'\2\0\0\0\0\1'; AP=b'\2\0\0\0\0\2'; bad=0
def ie(g): return bytes([48,20,1,0,0,15,172,g,1,0,0,15,172,4,1,0,0,15,172,2,0,0])
class Peer:
    def __init__(s,group=4,phrase='long enough',mine=None):
        a,b=socket.socketpair(socket.AF_UNIX,socket.SOCK_DGRAM); s.s=a; a.settimeout(.4)
        s.p=subprocess.Popen([exe,phrase,'net',str(group)],stdout=subprocess.PIPE,preexec_fn=lambda:os.dup2(b.fileno(),3),pass_fds=(3,b.fileno()),text=True); b.close()
        s.pmk=hashlib.pbkdf2_hmac('sha1',(mine or phrase).encode(),b'net',4096,32); s.rc=0; s.an=os.urandom(32); s.g=group; s.gtk=os.urandom(32 if group==2 else 16); s.ptk=None
    def send(s,ki,nonce=bytes(32),kd=b'',rc=None,kck=None,flip=False):
        if rc is None: s.rc+=1; rc=s.rc
        k=struct.pack('>BHHQ',2,ki,16,rc)+nonce+bytes(16)+bytes(8)+bytes(8)+bytes(16)+struct.pack('>H',len(kd))+kd; b=struct.pack('>BBH',2,3,len(k))+k
        if ki&0x100: m=hmac.new(kck or s.ptk[:16],b,'sha1').digest()[:16]; m=bytes([m[0]^flip])+m[1:]; b=b[:81]+m+b[97:]
        s.s.send(STA+AP+b'\x88\x8e'+b); out=[]
        while 1:
            l=s.p.stdout.readline().split()
            if l[0]=='said': return int(l[1]),out,s.recv()
            out.append(l)
    def recv(s):
        try: return s.s.recv(2048)
        except socket.timeout: return None
    def m1(s,**k):
        r=s.send(0x8a,s.an,**k); f=r[2]
        if f:
            s.sn=f[31:63]; d=min(STA,AP)+max(STA,AP)+min(s.an,s.sn)+max(s.an,s.sn); s.ptk=b''.join(hmac.new(s.pmk,b'Pairwise key expansion\0'+d+bytes([i]),'sha1').digest() for i in range(3))[:48]
            s.good=hmac.new(s.ptk[:16],f[14:95]+bytes(16)+f[111:],'sha1').digest()[:16]==f[95:111]
        return r
    def kde(s,rsn=None): x=(ie(s.g) if rsn is None else rsn)+b'\xdd'+bytes([6+len(s.gtk),0,15,172,1,1,0])+s.gtk; x+=b'\xdd'; x+=bytes(-len(x)%8); return wrap(s.ptk[16:32],x)
    def m3(s,rsn=None,**k): return s.send(0x13ca,s.an,s.kde(rsn),**k)
    def g1(s): x=b'\xdd'+bytes([6+len(s.gtk),0,15,172,1,2,0])+s.gtk+b'\xdd'; x+=bytes(-len(x)%8); return s.send(0x1382,bytes(32),wrap(s.ptk[16:32],x))
def ok(what,c):
    global bad
    print('ok  ' if c else 'FAIL',what); bad|=not c
for g in 4,2:
    p=Peer(g); r=p.m1(); ok('message 2, its mic right, group %d'%g,r[0]==2 and p.good)
    r=p.m3(); want=p.gtk if g==4 else p.gtk
    ok('message 3: both keys in, message 4 out',r[0]==1 and [k[1] for k in r[1]]==['pair','group'] and r[1][0][3]==p.ptk[32:48].hex() and r[1][1][3]==want.hex() and r[2])
    r=p.m3(); ok('message 3 again: message 4, and no key put in twice (krack)',r[0]==1 and not r[1] and r[2])
    old=p.rc; r=p.m3(rc=old); ok('a replayed message 3 is not answered',r[0]==0 and not r[1] and not r[2])
    r=p.g1(); ok('the same group key again is not put in',r[0]==0 and r[2] and (not r[1] or r[1][0][2]=='2'))
    p.gtk=os.urandom(len(p.gtk)); r=p.g1(); ok('a new group key is',len(r[1])==1 and r[1][0][3]==p.gtk.hex() and r[2])
    p.an=os.urandom(32); r=p.m1(); x=p.ptk; ok('new pairwise keys can be asked for',r[0]==2 and p.good); r=p.m3(); ok('and come',r[1] and r[1][0][3]==x[32:48].hex())
p=Peer(); p.m1(); a=p.sn; p.m1(); ok('message 1 twice gets the same nonce',a==p.sn)
r=p.m3(flip=True); ok('a wrong mic is not answered',r[0]==0 and not r[1] and not r[2])
r=p.m3(rsn=ie(2)); ok('an rsn that is not the beacon\'s ends it',r[0]==-1)
p=Peer(mine='something else'); p.m1(); ok('another passphrase: the mic is wrong, as it should be',not p.good); r=p.m3(); ok('and no key goes in',r[0]==0 and not r[1])
p=Peer(); p.m1(); p.m3(); k=p.ptk; an=p.an; p.an=os.urandom(32); f=p.m1(); p.ptk=k; p.gtk=os.urandom(16); r=p.g1(); ok('a forged message 1 does not break the keys in use',r[1] and r[1][0][1]=='group')
p=Peer(); p.m1()
for n in range(300): p.s.send(STA+AP+b'\x88\x8e'+os.urandom(n)); p.p.stdout.readline()
r=p.m3(); ok('300 frames of noise, then it still works',r[0]==1)
sys.exit(bad)
