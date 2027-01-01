#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# pairs.py (araubi, MIT): summary of a CSV written by VRAMMD6B.COM.
# Usage: python3 pairs.py [-v] < VRAMMD6B.CSV
# For each row (N = distance between the two writes of a pair): pairs without
# a failure, and failures by type
#   S1/S2 = the 1st / 2nd write of the pair is lost and what follows is
#           shifted one address down
#   A1/A2 = it is lost and one address is left unwritten (nothing shifts)
#   K1/K2 = an address is skipped after the 1st / 2nd write, no data lost
#   W     = a byte that does not fit (repeated or foreign)
# "run"   = failures in the 96 writes in a row (17 T-states apart) at the
#           start of each pass.
import sys
from collections import Counter
NANCLA=96; NPAR=224; NTOT=NANCLA+2*NPAR
def load(f):
    R={}
    for l in f:
        p=l.strip().split(',')
        if p[0]=='D' and len(p)>4 and len(p[4])>=2048:
            R[(int(p[1],16),p[2],int(p[3],16))]=bytes.fromhex(p[4][:2048])
    return R
def events(d):
    last=-1; seq=[]
    for a,v in enumerate(d):
        if last>=NTOT-1: break
        c=None
        for dd in range(last+1,min(last+10,NTOT)):
            if (dd&255)==v: c=dd;break
        # EEh is also the fill value: when it is not exactly the expected
        # byte, it only counts as data if the next byte confirms it
        if c is not None and v==0xEE and c!=last+1:
            if not (a+1<len(d) and d[a+1]==((c+1)&255)): c=None
        if c is None:
            seq.append(('H',) if v==0xEE else ('W',v)); continue
        seq.append(('D',c)); last=c
    return seq,last
def classify(seq):
    ev=[]; last=-1
    for i,t in enumerate(seq):
        if t[0]=='D':
            n=t[1]-last-1
            nxt=seq[i+1][0] if i+1<len(seq) else None
            for j in range(n):
                ev.append((last+1+j,'A' if (nxt=='H' and j==n-1) else 'S'))
            if nxt=='H' and n>0: seq[i+1]=('h',)
            last=t[1]
        elif t[0]=='H':
            if last<NTOT-1: ev.append((last,'K'))
        elif t[0]=='W': ev.append((last,'W'))
    return ev
if __name__=='__main__':
    sys.stdin.reconfigure(errors='replace')
    R=load(sys.stdin); verb='-v' in sys.argv
    names=sorted(set(k[1] for k in R))
    print('row   passes    pairs  good   S1   S2   A1   A2   K1   K2    W  | run')
    for n in names:
        c=Counter(); np_=0; anc=0
        for k in sorted(R):
            if k[1]!=n: continue
            np_+=1; ev=classify(events(R[k])[0]); bad=set(); det=[]
            for i,ty in ev:
                if i<NANCLA: anc+=1; continue
                p=(i-NANCLA)//2; w=(i-NANCLA)%2+1; bad.add(p)
                c[ty if ty=='W' else '%s%d'%(ty,w)]+=1; det.append('%d:%s%d'%(p,ty,w))
            c['good']+=NPAR-len(bad)
            if verb: print('   ',k,' '.join(det))
        print('%s   %4d   %6d %5d %4d %4d %4d %4d %4d %4d %4d  | %d'%(n,np_,np_*NPAR,c['good'],c['S1'],c['S2'],c['A1'],c['A2'],c['K1'],c['K2'],c['W'],anc))
