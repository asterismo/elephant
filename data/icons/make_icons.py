#!/usr/bin/env python3
# make_icons.py - dibuja el ícono y el logo de Elephant en estilo GNUstep /
# WindowMaker, con las mismas reglas que los programas de Santiago Roland
# Alvarez (@asterismo) (RhinoChat, LynxView, PelicanMail...):
#   - el ÍCONO (elephant.svg/.png): lo que hace el programa en grande (unas
#     tarjetas de publicaciones, como las columnas de Mastodon) y el elefante
#     chico abajo a la izquierda. Es el de la ventana, la barra de tareas,
#     el menú y el dock. De 16 a 24 px va sin el elefante.
#   - el LOGO (elephant-logo.svg/.png): el elefante de perfil, mirando a la
#     derecha, sosteniendo una publicación con la trompa. Va en Ayuda →
#     Acerca de y en el README.
# Lienzo de 64x64, luz arriba a la izquierda y sombra suave abajo a la
# derecha; contorno fino oscuro, degradés cortos y brillos blancos.
#
# Uso (desde la raíz del proyecto):  make icons
#                               o:  python3 data/icons/make_icons.py
#     python3 data/icons/make_icons.py --hoja hoja.png   ícono y logo juntos
# Necesita rsvg-convert (Slackware: librsvg, en la serie l; Debian/Ubuntu:
# librsvg2-bin) para pasar el SVG a PNG.
#
# Copyright (C) 2026 Santiago Roland Alvarez (@asterismo). Logo: CC BY-SA 4.0
import os
import re
import subprocess
import sys
import tempfile

LINE = 'stroke="#1c1c22" stroke-width="1" stroke-linejoin="round"'


def lg(id_, c1, c2, x1=0, y1=0, x2=0, y2=1):
    return (f'<linearGradient id="{id_}" x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}">'
            f'<stop offset="0" stop-color="{c1}"/><stop offset="1" stop-color="{c2}"/>'
            '</linearGradient>')


def rg(id_, c1, c2, cx=.35, cy=.3, r=.8):
    return (f'<radialGradient id="{id_}" cx="{cx}" cy="{cy}" r="{r}">'
            f'<stop offset="0" stop-color="{c1}"/><stop offset="1" stop-color="{c2}"/>'
            '</radialGradient>')


COMMON = (
    '<filter id="sh" x="-20%" y="-20%" width="140%" height="140%">'
    '<feGaussianBlur stdDeviation="1.6"/></filter>'
    + lg("gloss", "#ffffff", "#ffffff00")
)


def eye(x, y, r=2.6, iris="#1a1a1a", ring="#ffffff"):
    return (f'<circle cx="{x}" cy="{y}" r="{r}" fill="{ring}" {LINE}/>'
            f'<circle cx="{x + .4}" cy="{y + .2}" r="{r * .62}" fill="{iris}"/>'
            f'<circle cx="{x - r * .25}" cy="{y - r * .3}" r="{r * .28}" fill="#fff"/>')


# ---- la publicación: tarjeta con avatar, texto y contadores -----------
CARD_DEFS = (lg("card", "#ffffff", "#d9e0ea") + lg("cava", "#8c8dff", "#4b4cd6")
             + lg("cback", "#eef1f6", "#b9c3d1"))


def card(x, y, w=24, h=18, rot=6, fill="card", lines=True):
    t = f'transform="rotate({rot} {x + w / 2} {y + h / 2})"'
    out = (f'<g {t}><rect x="{x}" y="{y}" width="{w}" height="{h}" rx="2.5" fill="url(#{fill})" {LINE}/>'
           f'<path d="M{x + 2.5} {y + 1.3} h{w - 5}" stroke="#fff" stroke-width="1" opacity=".9"/>')
    if lines:
        a = h * .27                                   # avatar
        out += (f'<rect x="{x + 2.4}" y="{y + 2.6}" width="{a}" height="{a}" rx="1.2" '
                f'fill="url(#cava)" stroke="#2b2c7a" stroke-width=".5"/>'
                f'<path d="M{x + 3.6 + a} {y + 3.8} h{w * .38}" stroke="#3a3f4c" stroke-width="1.3" stroke-linecap="round"/>'
                f'<path d="M{x + 3.6 + a} {y + 6.3} h{w * .24}" stroke="#9aa4b4" stroke-width="1" stroke-linecap="round"/>'
                + "".join(f'<path d="M{x + 2.6} {y + h * f} h{w * k}" stroke="#7c8698" stroke-width="1" stroke-linecap="round"/>'
                          for f, k in ((.55, .78), (.70, .62)))
                + f'<path d="M{x + 2.6} {y + h - 2.6} h1.6 M{x + 7} {y + h - 2.6} h1.6 M{x + 11.4} {y + h - 2.6} h1.6" '
                  f'stroke="#6364ff" stroke-width="1.3" stroke-linecap="round"/>')
    return out + '</g>'


# ---- Elephant: elefante de perfil con la publicación en la trompa ------
ele_defs = (CARD_DEFS + rg("ele", "#ccd4e0", "#66728a", .38, .28, .85)
            + rg("eear", "#c3ccd9", "#5a6580", .55, .35, .8)
            + lg("einner", "#f3c3cb", "#c98a98") + lg("tusk", "#fffaf0", "#d8c49c"))
# cabeza con la frente alta, cuello y lomo hasta abajo
ele_head = ('M14 33 C13 21 20 12 30.5 11.5 C40 11 46.5 17 47.5 25 C48 29 47.2 32.5 45.5 35.5 '
            'C43.5 39 39.5 41 35.5 42 C33.5 45 32.8 49 33 53 L33.5 62 L-3 62 L-3 34.5 '
            'C0 33.8 3.5 33.3 7 33.1 C10 33 12.5 33 14 33 Z')
# (lo de abajo a la izquierda es el lomo: sale casi horizontal por debajo
#  de la oreja hacia el borde, como si el cuerpo siguiera fuera del dibujo)
# la oreja grande, por delante de la nuca
ele_ear = ('M22.5 15.5 C14.5 12.5 5.5 17 5 27.5 C4.5 37 9.5 44.5 17 46.5 C21 47.5 24.6 44.5 25.4 39.5 '
           'C26.2 33 25.6 23.5 22.5 15.5 Z')
# la trompa: un trazo grueso que baja y apoya la punta sobre la publicación
TRUNK = 'M44.5 31 C48.5 35.5 49.5 40.5 47.8 45.2 C47 47.6 47.8 49.6 50.4 49.6'
ele = (f'<path d="{ele_head}" fill="url(#ele)" {LINE}/>'
       '<path d="M19 20 C23 15 29 13 35 13.5" stroke="#f2f5fa" stroke-width="1.6" fill="none" opacity=".75" stroke-linecap="round"/>'
       f'<path d="{ele_ear}" fill="url(#eear)" {LINE}/>'
       '<path d="M21 19 C15.5 17.5 9.8 21 9.4 28 C9.2 34 12.5 40 17 41.8 C20 42.8 22.2 40.5 22.6 37 '
       'C23.2 31.5 22.8 24 21 19 Z" fill="url(#einner)" opacity=".85"/>'
       '<path d="M8 24 C9 20 12 18 15 17.5" stroke="#eef2f8" stroke-width="1.2" fill="none" opacity=".7" stroke-linecap="round"/>'
       + card(37, 42, 24, 18, 6)
       # trompa: contorno oscuro y relleno, y sus arrugas
       + f'<path d="{TRUNK}" stroke="#1c1c22" stroke-width="8.6" fill="none" stroke-linecap="round"/>'
       + f'<path d="{TRUNK}" stroke="#8994a8" stroke-width="6.6" fill="none" stroke-linecap="round"/>'
       + '<path d="M45.6 30.6 C48 34.5 48.8 38.5 48 42" stroke="#c4ccd8" stroke-width="1.6" fill="none" opacity=".8" stroke-linecap="round"/>'
       + "".join(f'<path d="M{x} {y} l{dx} {dy}" stroke="#4a5468" stroke-width=".7" stroke-linecap="round"/>'
                 for x, y, dx, dy in ((46.6, 36.4, 4.6, -1), (47, 39.6, 4.8, -.2), (46.8, 42.8, 4.6, .8)))
       # el colmillo asoma por delante de la trompa
       + f'<path d="M41 37 C44.5 39.8 49.5 40.4 54.5 37.8 C51.5 42.4 45.5 43.4 40.6 40.4 Z" fill="url(#tusk)" {LINE}/>'
       + '<path d="M43.5 39.2 C46.5 40.4 49.5 40.4 52 39.4" stroke="#fff" stroke-width=".7" fill="none" opacity=".9"/>'
       + eye(36.5, 23, 2.3, "#1a1d24", "#f6f8fb")
       + '<path d="M33.2 20 C34.6 18.6 37 18.2 39 19" stroke="#3c4556" stroke-width=".8" fill="none"/>')
ele_sh = f'<path d="{ele_head}"/><path d="{ele_ear}"/><rect x="37" y="42" width="24" height="18" transform="rotate(6 49 51)"/>'

# el elefante solo (para el ícono), sin la publicación
ANIMAL = ele.replace(card(37, 42, 24, 18, 6), "")


def thick(svg, width):
    """El mismo dibujo con otro grosor de contorno (para dibujarlo achicado)."""
    return svg.replace('stroke-width="1" stroke-linejoin', f'stroke-width="{width}" stroke-linejoin')


def big_object():
    """(dibujo, sombra, caja x0 y0 w h): dos publicaciones, una detrás de la otra."""
    global LINE
    keep, LINE = LINE, LINE.replace('stroke-width="1"', 'stroke-width=".5"')   # se agranda ~2 veces
    try:
        obj = card(3, 0, 22, 17, 5, "cback", lines=False) + card(0, 4, 24, 18, -3)
        sh = '<rect x="3" y="0" width="22" height="17" transform="rotate(5 14 8.5)"/>' \
             '<rect x="0" y="4" width="24" height="18" transform="rotate(-3 12 13)"/>'
        return obj, sh, (-.5, -.5, 26, 23.5)
    finally:
        LINE = keep


APP = "elephant"
TITLE = "Elephant"
SIZES = (16, 22, 24, 32, 48, 64, 128, 256)   # el ícono
SMALL = 24                                   # hasta acá, sin el elefante
LOGO_SIZES = (48, 64, 128, 256)              # el logo


def logo_svg():
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="64" height="64" viewBox="0 0 64 64">'
            f'<!-- {TITLE}: logo de Santiago Roland Alvarez (@asterismo), CC BY-SA 4.0 -->'
            f'<defs>{COMMON}{ele_defs}</defs>'
            f'<g opacity=".38" filter="url(#sh)" transform="translate(2.2 2.6)">{ele_sh}</g>'
            f'{ele}</svg>\n')


def icon_svg(animal=True):
    obj, osh, (x0, y0, w, h) = big_object()
    s = min(50 / w, 47 / h)
    big = (f'transform="translate({64 - 6 - (w + x0) * s:.2f} {5 + (47 - h * s) / 2 - y0 * s:.2f}) '
           f'scale({s:.3f})"')
    out = (f'<svg xmlns="http://www.w3.org/2000/svg" width="64" height="64" viewBox="0 0 64 64">'
           f'<!-- {TITLE}: ícono de Santiago Roland Alvarez (@asterismo), CC BY-SA 4.0 -->'
           f'<defs>{COMMON}{ele_defs}</defs>'
           f'<g opacity=".38" filter="url(#sh)" transform="translate(2.2 2.6)"><g {big}>{osh}</g></g>'
           f'<g {big}>{obj}</g>')
    if animal:
        head = "".join(re.findall(r'<path d="[^"]*"/>', ele_sh))   # sombra de cabeza y oreja
        t = 'transform="translate(1 29) scale(.5)"'
        out += (f'<g opacity=".45" filter="url(#sh)" transform="translate(1.4 1.6)"><g {t}>{head}</g></g>'
                f'<g {t}>{thick(ANIMAL, 1.8).replace("stroke-width=\"8.6\"", "stroke-width=\"9.8\"")}</g>')
    return out + '</svg>\n'


def render(svg_path, png_path, size):
    os.makedirs(os.path.dirname(png_path), exist_ok=True)
    try:
        subprocess.run(["rsvg-convert", "-w", str(size), "-h", str(size),
                        "-o", png_path, svg_path], check=True)
    except FileNotFoundError:
        raise SystemExit("Falta rsvg-convert: en Slackware viene con librsvg (serie l); "
                         "en Debian/Ubuntu: sudo apt install librsvg2-bin")


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def path_for(base, name, size=None):
    """Árbol hicolor, igual que se instala: hicolor/NxN/apps/NOMBRE.png."""
    if size is None:
        return os.path.join(base, "hicolor", "scalable", "apps", name + ".svg")
    return os.path.join(base, "hicolor", "%dx%d" % (size, size), "apps", name + ".png")


def make(base):
    svg = path_for(base, APP)
    write(svg, icon_svg())
    tmp = tempfile.mkdtemp()
    small = os.path.join(tmp, APP + "-chico.svg")
    write(small, icon_svg(animal=False))
    for n in SIZES:
        render(small if n <= SMALL else svg, path_for(base, APP, n), n)
    svg = path_for(base, APP + "-logo")
    write(svg, logo_svg())
    for n in LOGO_SIZES:
        render(svg, path_for(base, APP + "-logo", n), n)
    print("Ícono y logo de %s generados en %s" % (APP, os.path.normpath(base)))


def sheet(out):
    """Ícono (con y sin elefante) y logo a 128 y 48 px (necesita ImageMagick)."""
    tmp = tempfile.mkdtemp()
    pngs = []
    for name, text in (("icono", icon_svg()), ("icono-chico", icon_svg(False)), ("logo", logo_svg())):
        p = os.path.join(tmp, name + ".svg")
        write(p, text)
        for n in (128, 48, 24):
            render(p, os.path.join(tmp, "%s-%d.png" % (name, n)), n)
            pngs.append(os.path.join(tmp, "%s-%d.png" % (name, n)))
    subprocess.run(["montage"] + pngs + ["-geometry", "+12+12", "-tile", "3x",
                                         "-background", "#e7e7e7", out], check=True)
    print("Hoja:", out)


# ---- íconos de acciones (barra de herramientas y cabeceras) -----------
# Propios y a color, así se ven en cualquier tema (los de algunos temas de
# íconos son grises oscuros y desaparecen con el tema oscuro).
import math

ACTION_SIZES = (16, 22, 24, 32)


def _arc_arrow(cx, cy, r, a0, a1, width, color_id):
    """Arco de a0 a a1 grados (sentido antihorario en pantalla) con punta."""
    def pt(a):
        return cx + r * math.cos(math.radians(a)), cy - r * math.sin(math.radians(a))
    x0, y0 = pt(a0)
    x1, y1 = pt(a1)
    large = 1 if (a1 - a0) % 360 > 180 else 0
    arc = f'M{x0:.2f} {y0:.2f} A{r} {r} 0 {large} 0 {x1:.2f} {y1:.2f}'
    # punta: triángulo en la dirección de la tangente al final del arco
    t = math.radians(a1)
    dx, dy = -math.sin(t), -math.cos(t)            # avance en pantalla
    nx, ny = math.cos(t), -math.sin(t)             # hacia afuera del círculo
    tip = (x1 + dx * 12, y1 + dy * 12)
    b1 = (x1 + nx * 11.5, y1 + ny * 11.5)
    b2 = (x1 - nx * 11.5, y1 - ny * 11.5)
    head = f'M{tip[0]:.2f} {tip[1]:.2f} L{b1[0]:.2f} {b1[1]:.2f} L{b2[0]:.2f} {b2[1]:.2f} Z'
    return (f'<path d="{arc}" stroke="#1c1c22" stroke-width="{width + 2.4}" fill="none"/>'
            f'<path d="{head}" fill="url(#{color_id})" stroke="#1c1c22" stroke-width="1.4" stroke-linejoin="round"/>'
            f'<path d="{arc}" stroke="url(#{color_id})" stroke-width="{width}" fill="none"/>')


def refresh_svg():
    d = lg("ablue", "#9ccbff", "#2f6db5")
    body = (_arc_arrow(32, 32, 19, -30, 128, 7.5, "ablue")
            + _arc_arrow(32, 32, 19, 150, 308, 7.5, "ablue")
            + '<path d="M19 19 C23 15 28 13.5 33 13.5" stroke="#fff" stroke-width="1.6" fill="none" opacity=".7" stroke-linecap="round"/>')
    return _action_svg("Refresh", d, body)


def top_svg():
    d = lg("agreen", "#b8f07a", "#4e9a06") + lg("abar", "#8fa8c8", "#3d5a80")
    arrow = 'M32 17 L53 38 L41 38 L41 56 L23 56 L23 38 L11 38 Z'
    body = (f'<rect x="10" y="6" width="44" height="7" rx="2" fill="url(#abar)" {LINE.replace('stroke-width="1"', 'stroke-width="1.6"')}/>'
            f'<path d="{arrow}" fill="url(#agreen)" {LINE.replace('stroke-width="1"', 'stroke-width="1.6"')}/>'
            '<path d="M32 21.5 L46 35.5" stroke="#efffd8" stroke-width="1.6" opacity=".8" stroke-linecap="round"/>')
    return _action_svg("Go to the top", d, body)


def _action_svg(title, defs, body):
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="64" height="64" viewBox="0 0 64 64">'
            f'<!-- Elephant, {title}: Santiago Roland Alvarez (@asterismo), CC BY-SA 4.0 -->'
            f'<defs>{COMMON}{defs}</defs>'
            f'<g opacity=".35" filter="url(#sh)" transform="translate(1.6 2)">{body}</g>{body}</svg>\n')


ACTIONS = {"elephant-refresh": refresh_svg, "elephant-go-top": top_svg}


def make_actions(base):
    for name, fn in ACTIONS.items():
        svg = os.path.join(base, "hicolor", "scalable", "actions", name + ".svg")
        write(svg, fn())
        for n in ACTION_SIZES:
            render(svg, os.path.join(base, "hicolor", "%dx%d" % (n, n), "actions", name + ".png"), n)
    print("Íconos de acciones generados")


if __name__ == "__main__":
    args = sys.argv[1:]
    if args[:1] == ["--hoja"]:
        sheet(args[1] if len(args) > 1 else "hoja.png")
    else:
        make(os.path.dirname(os.path.abspath(__file__)))
        make_actions(os.path.dirname(os.path.abspath(__file__)))
