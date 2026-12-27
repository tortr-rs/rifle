# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 The Chamesle Project
"""joey in a terminal of its own: editing, screens, refusals, and kills while it saves. tests/joey.py [JOEY]"""
import os,pty,shutil,tempfile,time,select,struct,fcntl,termios,signal,random,re,sys,stat,unicodedata
J=os.path.abspath(sys.argv[1]) if len(sys.argv)>1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))+'/bin/joey'
D=tempfile.mkdtemp(prefix='joey-test.',dir='/var/tmp'); ok=bad=0
def ck(n,c,x=''):
    global ok,bad
    if c: ok+=1
    else: bad+=1; print('FAIL',n,x)
class E:
    def __init__(s,*a,rows=24,cols=80,env=None):
        s.pid,s.fd=pty.fork()
        if not s.pid:
            time.sleep(.05); os.chdir(D); os.execve(J,['joey',*a],env or dict(os.environ,TERM='xterm'))
        fcntl.ioctl(s.fd,termios.TIOCSWINSZ,struct.pack('4H',rows,cols,0,0)); s.o=b''; s.rows,s.cols=rows,cols; s.wait(.2)
    def wait(s,t=.05):
        while select.select([s.fd],[],[],t)[0]:
            try: d=os.read(s.fd,65536)
            except OSError: return
            if not d: return
            s.o+=d
    def k(s,b,t=.05): b=b if isinstance(b,bytes) else b.encode(); os.write(s.fd,b); s.wait(.4 if b'\x13' in b else t); return s
    def screen(s):
        g=[[' ']*s.cols for _ in range(s.rows)]; y=x=0; t=s.o.decode('utf8','replace')
        for m in re.finditer(r'\x1b\[([?0-9;]*)([A-Za-z])|([^\x1b])',t,re.S):
            a,c,ch=m.groups()
            if ch:
                if ch=='\n': y=min(y+1,s.rows-1); continue
                if ch=='\r': x=0; continue
                w=0 if unicodedata.combining(ch) else 2 if unicodedata.east_asian_width(ch) in 'WF' else 1
                if x<s.cols and w: g[y][x]=ch
                if w==2 and x+1<s.cols: g[y][x+1]=''
                x+=w; continue
            if c=='H': p=[int(v or 1) for v in (a or '1;1').split(';')]; y,x=min(p[0],s.rows)-1,p[1]-1
            elif c=='K': g[y][x:]=[' ']*(s.cols-x)
            elif c=='J':
                if a=='2': g=[[' ']*s.cols for _ in range(s.rows)]
                else:
                    g[y][x:]=[' ']*(s.cols-x)
                    for q in range(y+1,s.rows): g[q]=[' ']*s.cols
        s.cur=(y,x); return [''.join(l).rstrip() for l in g]
    def end(s):
        s.wait(.1)
        for _ in range(100):
            p,st=os.waitpid(s.pid,os.WNOHANG)
            if p: os.close(s.fd); return st
            time.sleep(.02)
        os.kill(s.pid,9); os.waitpid(s.pid,0); os.close(s.fd); return 'hung'
def w(n,b,m=0o644): open(D+'/'+n,'wb').write(b); os.chmod(D+'/'+n,m)
def r(n): return open(D+'/'+n,'rb').read()
def left(): return [f for f in os.listdir(D) if '.joey-' in f]
os.chdir(D)
e=E('new.txt'); ck('new says so','new file' in e.screen()[0]); e.k('hello\rworld\x13'); e.k('\x18'); ck('new',e.end()==0 and r('new.txt')==b'hello\nworld'); ck('new mode',stat.S_IMODE(os.stat('new.txt').st_mode)==0o644)
e=E('never.txt'); e.k('\x18'); e.end(); ck('untouched new is not made',not os.path.exists('never.txt'))
w('a.txt',b'one\ntwo\nthree\n',0o640); e=E('a.txt'); e.k('\x1b[B').k('X').k('\x1b[F').k('Y').k('\x13').k('\x18'); e.end(); ck('edit',r('a.txt')==b'one\nXtwoY\nthree\n',r('a.txt')); ck('mode kept',stat.S_IMODE(os.stat('a.txt').st_mode)==0o640)
L=b''.join(b'line %d\n'%i for i in range(1,501)); w('long.txt',L); e=E('long.txt'); e.k('\x1b[6~'*5); sc=e.screen(); ck('page down',sc[e.cur[0]]=='line 111',(sc[e.cur[0]],e.cur)); e.k('\x1b[B'*200); sc=e.screen(); ck('down',sc[e.cur[0]]=='line 311',sc[e.cur[0]]); ck('title stays','joey: long.txt' in sc[0]); e.k('Z\x13').k('\x18'); e.end(); ck('long',r('long.txt')==L.replace(b'line 311\n',b'Zline 311\n'))
e=E('+250','long.txt'); sc=e.screen(); ck('+N',sc[e.cur[0]]=='line 250',sc[e.cur[0]]); e.k('\x1b[A'*249); sc=e.screen(); ck('to top',sc[1]=='line 1' and e.cur==(1,0),(sc[1],e.cur)); e.k('\x18'); e.end()
w('wide.txt',b'a'*300+b'END\nshort\n'); e=E('wide.txt'); e.k('\x1b[F'); sc=e.screen(); ck('long line end seen','END' in sc[1] and e.cur[1]<80,sc[1][-20:]); e.k('\x1b[H'); sc=e.screen(); ck('long line home',sc[1].startswith('aaa') and e.cur==(1,0)); e.k('\x1b[B'); ck('down from it',e.screen()[2]=='short'); e.k('\x18'); e.end(); ck('wide same',r('wide.txt')==b'a'*300+b'END\nshort\n')
U='é ا 漢字 e\u0301 😀\n'.encode(); w('u.txt',U); e=E('u.txt'); e.k('\x1b[C'); ck('one key one letter',(e.screen(),e.cur)[1]==(1,1),e.cur); e.k('\x7f'); e.k('ñ漢').k('\x13'); ck('utf8',r('u.txt')=='ñ漢 ا 漢字 e\u0301 😀\n'.encode(),r('u.txt')); e.k('\x1b[F\x7f\x7f\x7f').k('\x13').k('\x18'); e.end(); ck('utf8 erase',r('u.txt')=='ñ漢 ا 漢字 \n'.encode(),r('u.txt').decode())
B=bytes(range(256))*3; w('bin',B); e=E('bin'); e.k('x\x13').k('\x18'); e.end(); ck('bytes kept',r('bin')==b'x'+B)
w('t.txt',b'x'); e=E('t.txt'); e.k('\ta').k('\x13').k('\x18'); e.end(); ck('tab, no newline added',r('t.txt')==b'\tax')
w('c.txt',b'keep\n'); e=E('c.txt'); e.k('zz').k('\x18'); ck('asks','save it?' in e.screen()[0]); e.k('q'); ck('stays','zzkeep'==e.screen()[1]); e.k('\x18').k('n'); ck('n',e.end()==0 and r('c.txt')==b'keep\n')
e=E('c.txt'); e.k('zz').k('\x18').k('y'); ck('y',e.end()==0 and r('c.txt')==b'zzkeep\n')
w('ro.txt',b'mine\n',0o444); e=E('ro.txt'); ck('ro says','may not' in e.screen()[0]); e.k('zz\x13'); ck('ro refused','NOT saved' in e.screen()[0],e.screen()[0]); e.k('\x18').k('y'); ck('ro stays',e.screen()[1]=='zzmine'); e.k('\x18').k('n'); e.end(); ck('ro same',r('ro.txt')==b'mine\n')
w('sec',b's\n',0); e=E('sec'); st=e.end(); ck('unreadable refused',st not in(0,'hung')); os.chmod('sec',0o644); ck('sec same',r('sec')==b's\n')
os.mkdir('dir'); e=E('dir'); ck('dir refused',e.end() not in(0,'hung')); os.mkfifo('ff'); e=E('ff'); ck('fifo refused',e.end() not in(0,'hung'))
w('real',b'r\n'); os.symlink('real','ln'); e=E('ln'); e.k('q\x13').k('\x18'); e.end(); ck('symlink',os.path.islink('ln') and r('real')==b'qr\n',(e.screen()[0],r('real')))
w('h1',b'h\n'); os.link('h1','h2'); e=E('h1'); e.k('q\x13').k('\x18'); e.end(); ck('hard link',r('h2')==b'qh\n' and os.stat('h1').st_nlink==2)
os.mkdir('nd'); w('nd/f',b'n\n'); os.chmod('nd',0o555); e=E('nd/f'); e.k('q\x13').k('\x18'); e.end(); ck('file writable, directory not',r('nd/f')==b'qn\n'); os.chmod('nd',0o755)
w('o.txt',b'old\n'); e=E('o.txt'); time.sleep(.1); w('o.txt',b'by somebody else\n'); e.k('q\x13'); ck('changed under us','somebody else' in e.screen()[0]); ck('not over it',r('o.txt')==b'by somebody else\n'); e.k('\x13').k('\x18'); e.end(); ck('second ^S',r('o.txt')==b'qold\n')
w('hup.txt',b'h\n'); e=E('hup.txt'); e.k('text'); os.kill(e.pid,15); e.end(); g=left(); ck('TERM keeps the text',len(g)==1 and r(g[0])==b'texth\n' and r('hup.txt')==b'h\n',g); [os.unlink(x) for x in g]
w('hang.txt',b'h\n'); e=E('hang.txt'); e.k('text'); os.close(e.fd); time.sleep(.4); os.waitpid(e.pid,os.WNOHANG); g=left(); ck('closed terminal keeps the text',len(g)==1 and r(g[0])==b'texth\n',g); [os.unlink(x) for x in g]
big=os.urandom(1<<20).hex().encode()*8+b'\n'; big=b'\n'.join(big[i:i+70] for i in range(0,len(big),70))
n=0
for i in range(40):
    w('big',big); e=E('big'); e.wait(.3); os.write(e.fd,b'K'); e.wait(.1); os.write(e.fd,b'\x13'); time.sleep(random.random()*.2); os.kill(e.pid,9); os.waitpid(e.pid,0); os.close(e.fd); b=r('big'); ck('kill -9 while saving',b in(big,b'K'+big),len(b)); n+=b!=big; [os.unlink(x) for x in left()]
print('killed 40 times, new text',n,'old',40-n)
e=E('small.txt',rows=5,cols=20); e.k('abc\r'*10); sc=e.screen(); ck('tiny screen',1<=e.cur[0]<=4,e.cur); fcntl.ioctl(e.fd,termios.TIOCSWINSZ,struct.pack('4H',30,100,0,0)); e.wait(.1); e.rows,e.cols=30,100; e.o=b''; e.k('x'); ck('resize','x' in e.screen(),e.screen()[:13]); e.k('\x18').k('n'); e.end()
e=E('--help'); ck('help',e.end()==0)
ck('no leftovers',not left(),left()); print(ok,'ok',bad,'bad'); os.chdir('/'); shutil.rmtree(D); sys.exit(bad>0)
