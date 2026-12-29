"""Build Relay, an original courier robot for the player 0 slot."""
from argparse import ArgumentParser
from math import sin, cos, tau
from pathlib import Path
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED

from dcm import Mesh, I, ORIGIN

INK, STEEL, IVORY = 0x12152e, 0x38436a, 0xfff4dc
TANGERINE, GOLD, VERMILION = 0xff6413, 0xffb51c, 0xff3041
ICE, BEAM = -0x3dfaff, -0xe1ffff

# Animation channel numbers, including reserved visibility slots.
BODY = [-1] + [0]*9 + [9,10,11,12,13,14,11,16,17,18,11,20,21,10,23,24,25,23,23,28,29] + [0]*5
WHEEL = [-1] + [0]*4 + [4]*16
X, Y, Z = range(3)


def body():
    m = Mesh(BODY)
    # Rest stance for a viewer. At runtime the DCA tracks supply local TRS.
    m.bind[10] = ((0, 4.5, 0), I)
    m.bind[23] = (ORIGIN, (0,0,-1, 0,1,0, 1,0,0))
    m.bind[27] = ((0, 1.4, 0), I)
    for sign, thigh, arm in [(1, 12, 24), (-1, 16, 28)]:
        m.bind[thigh] = ((sign*.45, -.25, 0), (0,-1,0, 0,0,-1, 1,0,0))
        m.bind[thigh+1] = ((1.3, 0, 0), I)
        m.bind[thigh+2] = ((1.6, 0, 0), (0,0,1, -1,0,0, 0,-1,0))
        m.bind[thigh+3] = ((0, -1.35, 1), I)
        m.bind[arm] = ((0, 1, sign*.65), (0,0,sign, 1,0,0, 0,sign,0))
        m.bind[arm+1] = ((1, 0, 0), I)
        m.bind[arm+2] = ((1.4, 0, 0), (sign,0,0, 0,0,sign, 0,-1,0))

    # Helmet. Local -X is forward, +/-Z are the two sides.
    h = 27
    m.shell(h, Y, (.17, 0, 0), (1.85, 1.98), [
        (-.32, 0, INK), (-.32, .58, STEEL), (-.07, .82, TANGERINE),
        (.46, .98, TANGERINE), (1.75, 1, TANGERINE), (2.44, .96, GOLD),
        (2.96, .78, GOLD), (3.26, .51, GOLD), (3.26, 0, None)
    ], 12, True)
    # Wraparound dark face glass with mint LED bars.
    m.pod(h, (-1.07, 1.28, 0), (1.13, 1.03, 1.95), IVORY, .28)
    m.pod(h, (-1.20, 1.29, 0), (1.17, .92, 1.98), INK, .25)
    m.pod(h, (-1.07, 2.31, 0), (1.48, .18, 1.88), TANGERINE, .22)
    for s in (-1, 1):
        m.pod(h, (-2.37, 1.32, s*.89), (.09, .56, .26), ICE, .34)
        m.pod(h, (-2.455, 1.55, s*.89), (.032, .21, .175), BEAM)
        m.pod(h, (-1.57, 1.23, s*1.981), (.35, .18, .06), ICE)
        # Circular receivers inset into the angular helmet.
        m.shell(h, Z, (.44, 1.35, 1.86*s), (.99, .99),
                [(s*z, r, c) for z,r,c in [
                    (-.29, 0, INK), (-.29, 1, INK), (.22, 1, IVORY),
                    (.40, .88, IVORY), (.40, .65, STEEL), (.46, .58, INK),
                    (.46, .38, ICE), (.48, 0, None)]], 12)
        # Two swept antenna blades with bright tips.
        coords = [(.42, 2.38), (2.44, 4.19), (1.98, 2.37), (.86, 1.95)]
        sides = [[(x, y, s*z) for x,y in coords] for z in (1.02,1.39)]
        for edge in sides:
            m.face(h, STEEL, [edge[i] for i in (0,1,3,2)])
        for k, c in enumerate([INK, ICE, TANGERINE, INK]):
            m.face(h, abs(c), [e[j] for e in sides for j in (k-1,k)])
        m.pod(h, (2.37, 4.01, s*1.21), (.20, .29, .24), ICE)
    m.pod(h, (-.12, 3.24, 0), (.98, .09, .26), IVORY)

    # Short jacket, dark floating waist, red neck gasket and a signal lamp.
    m.pod(11, (0,-.14,0), (.62,.48,.63), INK)
    m.pod(23, (0,.67,0), (.79,.80,.90), IVORY)
    m.pod(23, (-.78,.70,0), (.15,.40,.39), INK)
    m.pod(23, (-.92,.75,0), (.09,.18,.21), ICE)
    m.pod(23, (0,1.39,0), (1.02,.31,1.16), VERMILION)
    m.pod(23, (1.14,.76,0), (.46,.68,.67), STEEL)
    m.pod(23, (1.56,.83,0), (.10,.43,.40), GOLD)

    for thigh in (12,16):
        m.pod(thigh, (.61,0,0), (.80,.32,.32), STEEL, axis=X)
        m.shell(thigh+1, X, ORIGIN, (.53,.53), [
            (-.26,0,INK), (-.16,.73,INK), (.29,.77,STEEL), (.98,.71,IVORY),
            (1.05,1.16,IVORY), (1.42,1.16,INK), (1.58,1,INK), (1.68,0,None)])
        foot = thigh+2
        m.pod(foot, (0,-.56,.39), (.76,.66,1.31), TANGERINE, .35)
        m.pod(foot, (0,-1.11,.39), (.80,.24,1.38), INK)
        m.pod(foot, (0,-.96,.39), (.81,.11,1.37), ICE)
        m.pod(foot, (0,-.60,1.35), (.74,.37,.46), IVORY)
        m.pod(foot, (0,-.40,-.14), (.80,.49,.18), GOLD)
        m.pod(foot, (0,-.51,-.89), (.45,.21,.16), VERMILION)
    for arm, sign in [(24,1),(28,-1)]:
        m.pod(arm, (.26,0,0), (.47,.47,.47), TANGERINE, axis=X)
        m.pod(arm, (.70,0,0), (.41,.24,.24), INK, axis=X)
        m.pod(arm+1, (.50,0,0), (.67,.31,.31), STEEL, axis=X)
        m.shell(arm+1, X, ORIGIN, (.58,.58), [
            (.66,0,INK), (.76,.89,TANGERINE), (1.10,1.08,ICE),
            (1.26,1.08,INK), (1.50,.91,INK), (1.50,0,None)])
        m.pod(arm+2, (.62*sign,0,0), (.79,.68,.65), IVORY, .32, axis=X)
        m.pod(arm+2, (1.14*sign,0,0), (.42,.59,.60), TANGERINE, .31, axis=X)
        m.pod(arm+2, (.41*sign,-.10,.56), (.48,.39,.31), IVORY)
    return m


def wheel():
    m = Mesh(WHEEL)
    for j in (2,3,4):
        m.bind[j] = ((0,3.4,0), I)
    # The hub follows node 4. The sixteen individually animated pads spin around X.
    for s in (-1,1):
        profile = [(0,1, INK), (.95,.98, STEEL), (1.49,.88,TANGERINE),
                   (2.02,.75,GOLD), (2.24,.63,INK), (2.27,.55,INK),
                   (2.27,.42,ICE), (2.35,.33,STEEL), (2.35,.21,IVORY), (2.39,0,None)]
        m.shell(4,X,ORIGIN,(3.06,3.06),[(x*s,r,c) for x,r,c in profile],16)
    for j in range(5,21):
        t = tau*(j-5)/16
        m.bind[j] = ((0,2.6*cos(t),2.6*sin(t)), (0,sin(t),-cos(t), 0,-cos(t),-sin(t), -1,0,0))
        m.pod(j, (0,-.51,0), (.62,.48,1.68), GOLD if j%4 else VERMILION, .24, sides=4)
        if j%2:
            for s in (-1,1):
                m.pod(j, (0,.13,1.97*s), (.32,.58,.31), ICE, .24, sides=4)
    return m


def build(filename):
    items = {
        'mod.ini': (b'[Mod]\nFormat=1\nId=relay\nName=Relay - Courier Robot\nVersion=1.0.0\n'
                    b'Description=An amber delivery bot with a turbine roll. Replaces the first playable character in 3D gameplay.\n'),
        'disc/player/son.dcm': body().encode('Relay'),
        'disc/player/son_ball.dcm': wheel().encode('RelayWheel'),
    }
    filename.parent.mkdir(parents=True, exist_ok=True)
    with ZipFile(filename, 'w') as archive:
        for path, data in items.items():
            entry = ZipInfo(path)
            entry.create_system = 3
            entry.external_attr = 0o100644 << 16
            archive.writestr(entry, data, compress_type=ZIP_DEFLATED, compresslevel=9)
            print(path, len(data), 'bytes')


if __name__ == '__main__':
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path, nargs='?', default=Path('build/dist/Relay.zip'))
    build(parser.parse_args().output)
