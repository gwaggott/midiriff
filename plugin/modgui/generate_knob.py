#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Procedural MOD rotary-control artwork. Requires Pillow; no input artwork.

The horizontal filmstrip is 64 square RGBA frames by default. Pointer and
ring use independent normalized values; optional layers support future meters.
"""
import argparse
import math
from pathlib import Path
from PIL import Image, ImageDraw, ImageColor


def rgb(s):
    return ImageColor.getcolor(s, 'RGB')


def blend(a, b, t):
    return tuple(round(x+(y-x)*t) for x,y in zip(a,b))


def stops_color(stops, t, mode):
    if t <= stops[0][0]:
        return stops[0][1]
    for (a, c), (b, d) in zip(stops, stops[1:]):
        if t < b:
            return c if mode == 'sections' else blend(c,d,(t-a)/(b-a))
    return stops[-1][1]


def parse_stops(s):
    out = [(float(p),rgb(c)) for p,c in (part.split(':',1) for part in s.split(','))]
    if not out or out[0][0] != 0 or any(not 0<=p<=1 for p,c in out) or any(a[0]>=b[0] for a,b in zip(out,out[1:])):
        raise ValueError('Stops must start at 0 and increase strictly, within 0..1')
    return out


def render(size, scale, pointer, ring, args, layer='both'):
    n=size*scale; cx=cy=n/2
    im=Image.new('RGBA',(n,n)); d=ImageDraw.Draw(im)
    def pt(r,a):
        a=math.radians(a)
        return (cx+n*r*math.cos(a),cy+n*r*math.sin(a))
    def circle(r,fill,outline=None,width=1):
        d.ellipse((cx-n*r,cy-n*r,cx+n*r,cy+n*r),fill=fill,outline=outline,width=width)
    def dash(r1,r2,a,col,w):
        p,q=pt(r1,a),pt(r2,a); w=max(1,round(n*w))
        d.line((p,q),fill=col,width=w)
        for x,y in (p,q):
            d.ellipse((x-w/2,y-w/2,x+w/2,y+w/2),fill=col)
    if layer in ('both','face'):
        circle(.318,rgb(args.edge))
        circle(.298,rgb(args.shadow))
        # Smooth vertical face gradient, clipped to a circular disc.
        face=Image.new('RGBA',(n,n)); fd=ImageDraw.Draw(face)
        for y in range(n):
            t=max(0,min(1,(y-(cy-.283*n))/(.566*n)))
            fd.line((0,y,n,y),fill=blend(rgb(args.face_top),rgb(args.face_bottom),t)+(255,))
        mask=Image.new('L',(n,n)); ImageDraw.Draw(mask).ellipse((cx-.283*n,cy-.283*n,cx+.283*n,cy+.283*n),fill=255)
        im.paste(face,(0,0),mask)
        d=ImageDraw.Draw(im)
        dash(.09,.235,args.start+args.sweep*pointer,rgb(args.pointer),.038)
    if layer in ('both','ring'):
        for i in range(args.segments):
            # Equal angular cells: the leading lit edge follows the pointer.
            t=(i+.5)/args.segments
            amount=max(0,min(1,ring*args.segments-i))
            if args.half_steps:
                amount=round(amount*2)/2
            active=stops_color(args.stops,t,args.colour_mode)
            col=blend(rgb(args.inactive),active,amount)
            dash(.365,.455,args.start+args.sweep*t,col,.026)
    return im.resize((size,size),Image.Resampling.LANCZOS)


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output',type=Path,default=Path(__file__).with_name('knob-teal.png'))
    p.add_argument('--size',type=int,default=78); p.add_argument('--frames',type=int,default=64)
    p.add_argument('--segments',type=int,default=32); p.add_argument('--scale',type=int,default=4)
    p.add_argument('--start',type=float,default=135); p.add_argument('--sweep',type=float,default=270)
    p.add_argument('--stops',default='0:#13e5bc,1:#13e5bc',help='Normalized position:colour pairs')
    p.add_argument('--colour-mode',choices=['gradient','sections'],default='gradient')
    p.add_argument('--inactive',default='#344d59'); p.add_argument('--pointer',default='#13e5bc')
    p.add_argument('--face-top',default='#303d47'); p.add_argument('--face-bottom',default='#18232c')
    p.add_argument('--edge',default='#42545f'); p.add_argument('--shadow',default='#101c25')
    p.add_argument('--half-steps',action=argparse.BooleanOptionalAction,default=True)
    p.add_argument('--layer',choices=['both','face','ring'],default='both')
    p.add_argument('--fixed-pointer',type=float); p.add_argument('--fixed-ring',type=float)
    a=p.parse_args()
    if min(a.size,a.scale,a.frames,a.segments)<1 or not 0<a.sweep<=360 or any(v is not None and not 0<=v<=1 for v in (a.fixed_pointer,a.fixed_ring)):
        p.error('Positive dimensions/counts, sweep in (0,360], and fixed values in [0,1] required')
    try:
        a.stops=parse_stops(a.stops)
        for name in ('inactive','pointer','face_top','face_bottom','edge','shadow'): rgb(getattr(a,name))
    except ValueError as e: p.error(str(e))
    strip=Image.new('RGBA',(a.size*a.frames,a.size))
    for i in range(a.frames):
        v=i/max(1,a.frames-1)
        strip.paste(render(a.size,a.scale,v if a.fixed_pointer is None else a.fixed_pointer,v if a.fixed_ring is None else a.fixed_ring,a,a.layer),(i*a.size,0))
    a.output.parent.mkdir(parents=True,exist_ok=True)
    strip.save(a.output,optimize=True)
    print(f'{a.output}: {strip.width} x {strip.height}, {a.frames} frames')

if __name__=='__main__': main()
