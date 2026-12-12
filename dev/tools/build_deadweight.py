#!/usr/bin/env python3
"""Build Peace's placeholder canvas kit bag and inventory silhouette."""
from pathlib import Path

from build_throwingknife import Mesh, icon, md3

ASSETS = Path(__file__).resolve().parents[2] / 'assets/baseq3'


def bag():
    mesh = Mesh()
    mesh.loft('sleeve', [(-3.3, 0, 0, 5.6, 3.1), (-2.8, 0, 0, 6.1, 3.6),
                         (2.8, 0, 0, 6.1, 3.6), (3.3, 0, 0, 5.6, 3.1)], sides=8)
    for side in (-3.2, 3.2):
        mesh.loft('pad', [(-3.7, side, -.4, 1.8, 1.9), (-3, side, -.4, 2, 2.2)], sides=8)
        mesh.rod('seam', (-3.6, side, 1.4), (-2.8, side, 2.9), .35)
    mesh.rod('grip', (0, -2, 3), (0, -1.5, 5), .35)
    mesh.rod('grip', (0, -1.5, 5), (0, 1.5, 5), .35)
    mesh.rod('grip', (0, 1.5, 5), (0, 2, 3), .35)
    return mesh


if __name__ == '__main__':
    model = ASSETS / 'models/weapons2/deadweight/bag.md3'
    model.parent.mkdir(parents=True, exist_ok=True)
    mesh = bag()
    model.write_bytes(md3(mesh, 'Peace Deadweight bag'))
    (ASSETS / 'icons/peace_deadweight.tga').write_bytes(icon(mesh))
