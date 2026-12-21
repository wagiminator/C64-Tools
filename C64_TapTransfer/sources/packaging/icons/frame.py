#!/usr/bin/env python3
"""Faenza-style game icon: frame.py --bg1 #hex --bg2 #hex --motif motif.svg -o out.svg"""
import argparse, re
ap = argparse.ArgumentParser()
ap.add_argument("--bg1", default="#2f7d9e", help="gradient colour at the bottom")
ap.add_argument("--bg2", default="#54a8cc", help="gradient colour at the top")
ap.add_argument("--motif", required=True, help="SVG file, 96x96 coordinates, drawn above the background, clipped to the tile")
ap.add_argument("--shadow", type=float, default=0.5, help="drop shadow opacity of the motif (0 = none)")
ap.add_argument("-o", "--out", required=True)
a = ap.parse_args()
m = re.sub(r"^.*?<svg[^>]*>|</svg>\s*$", "", open(a.motif).read(), flags=re.S)
flt = ' filter="url(#motifShadow)"' if a.shadow > 0 else ""
svg = f'''<svg xmlns="http://www.w3.org/2000/svg" width="96" height="96" viewBox="0 0 96 96">
  <defs>
    <linearGradient id="bg" x1="0" y1="90" x2="0" y2="6" gradientUnits="userSpaceOnUse">
      <stop offset="0" stop-color="{a.bg1}"/><stop offset="1" stop-color="{a.bg2}"/>
    </linearGradient>
    <linearGradient id="sh" x1="0" y1="95" x2="0" y2="4" gradientUnits="userSpaceOnUse">
      <stop offset="0" stop-color="#000" stop-opacity="1"/><stop offset="1" stop-color="#000" stop-opacity="0.59"/>
    </linearGradient>
    <linearGradient id="rimTop" x1="0" y1="6" x2="0" y2="64" gradientUnits="userSpaceOnUse">
      <stop offset="0" stop-color="#fff" stop-opacity="1"/><stop offset="1" stop-color="#fff" stop-opacity="0"/>
    </linearGradient>
    <radialGradient id="rimBot" cx="48" cy="90" r="48" gradientTransform="matrix(1.157 0 0 0.996 -7.55 0.2)" gradientUnits="userSpaceOnUse">
      <stop offset="0" stop-color="#fff" stop-opacity="1"/><stop offset="1" stop-color="#fff" stop-opacity="0"/>
    </radialGradient>
    <clipPath id="tile"><rect x="6" y="6" width="84" height="84" rx="6"/></clipPath>
    <filter id="motifShadow" x="-10%" y="-10%" width="120%" height="120%" color-interpolation-filters="sRGB">
      <feDropShadow dx="0.3" dy="0.3" stdDeviation="0.5" flood-color="#000" flood-opacity="{a.shadow}"/>
      <feDropShadow dx="0.3" dy="0.3" stdDeviation="0.5" flood-color="#000" flood-opacity="{a.shadow}"/>
    </filter>
  </defs>
  <g fill="url(#sh)">
    <rect x="1.97" y="3.97" width="92.06" height="91.06" rx="10.03" opacity="0.08"/>
    <rect x="2.97" y="4.97" width="90.06" height="89.06" rx="9.03" opacity="0.10"/>
    <rect x="4" y="6" width="88" height="87" rx="8" opacity="0.20"/>
    <rect x="5" y="7" width="86" height="85" rx="7" opacity="0.30"/>
    <rect x="6" y="7" width="84" height="84" rx="6" opacity="0.45"/>
  </g>
  <rect x="6" y="6" width="84" height="84" rx="6" fill="url(#bg)"/>
  <g clip-path="url(#tile)"><g{flt}>{m}</g></g>
  <path fill="url(#rimTop)" opacity="0.4" fill-rule="evenodd" d="M12 6h72a6 6 0 0 1 6 6v72a6 6 0 0 1-6 6H12a6 6 0 0 1-6-6V12a6 6 0 0 1 6-6zM12 8a5 5 0 0 0-5 5v72a5 5 0 0 0 5 5h72a5 5 0 0 0 5-5V13a5 5 0 0 0-5-5z"/>
  <path fill="url(#rimBot)" opacity="0.2" fill-rule="evenodd" d="M12 6h72a6 6 0 0 1 6 6v72a6 6 0 0 1-6 6H12a6 6 0 0 1-6-6V12a6 6 0 0 1 6-6zM12 7a5 5 0 0 0-5 5v71a5 5 0 0 0 5 5h72a5 5 0 0 0 5-5V12a5 5 0 0 0-5-5z"/>
</svg>
'''
open(a.out, "w").write(svg)
