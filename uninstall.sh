#!/bin/sh
# uninstall.sh - desinstala Elephant
#
#   ./uninstall.sh                 quita lo que instaló install.sh (o make install)
#   ./uninstall.sh --prefix /usr   si se instaló en otro lugar
#   ./uninstall.sh --purge         además borra tu configuración y la caché
#                                  (pregunta antes de borrar)
#   ./uninstall.sh --help
#
# Si se instaló como paquete de Slackware (./install.sh --package o el
# SlackBuild), lo quita con removepkg.

set -e
cd "$(dirname "$0")"

# ---- datos de esta app -------------------------------------------------
APP=elephant
NAME=Elephant
USER_DIRS="${XDG_CONFIG_HOME:-$HOME/.config}/elephant ${XDG_CACHE_HOME:-$HOME/.cache}/elephant"
PURGE_NOTE="OJO: incluye el acceso a tu cuenta de Mastodon (el token) y las preferencias."
# ------------------------------------------------------------------------

PREFIX=
PURGE=no

say() { printf '%s\n' "$*"; }
die() { printf '\nError: %s\n' "$*" >&2; exit 1; }

while [ $# -gt 0 ]; do
    case "$1" in
        --prefix)   [ -n "$2" ] || die "--prefix necesita una carpeta"; PREFIX=$2; shift ;;
        --prefix=*) PREFIX=${1#--prefix=} ;;
        --purge)    PURGE=yes ;;
        -h|--help)  sed -n '3,11p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *)          die "opción desconocida: $1 (ver --help)" ;;
    esac
    shift
done

quote() {
    for a; do printf "'%s' " "$(printf '%s' "$a" | sed "s/'/'\\\\''/g")"; done
}
as_root() {
    if [ "$(id -u)" -eq 0 ]; then
        "$@"
    elif command -v sudo >/dev/null 2>&1; then
        sudo "$@"
    else
        say "Hace falta la contraseña de root:"
        su -c "$(quote "$@")"
    fi
}

DONE=no

# paquete de Slackware
if [ -d /var/lib/pkgtools/packages ] || [ -d /var/log/packages ]; then
    for d in /var/lib/pkgtools/packages /var/log/packages; do
        if ls "$d/$APP"-[0-9]* >/dev/null 2>&1; then
            say "Quitando el paquete de Slackware de $NAME…"
            as_root /sbin/removepkg "$APP"
            DONE=yes
            break
        fi
    done
fi

# instalación con make install
if [ -z "$PREFIX" ] && [ -f .installed-prefix ]; then
    PREFIX=$(cat .installed-prefix)
fi
[ -n "$PREFIX" ] || PREFIX=/usr/local
if [ -e "$PREFIX/bin/$APP" ]; then
    say "Quitando $NAME de $PREFIX…"
    if [ -w "$PREFIX/bin" ]; then
        make uninstall PREFIX="$PREFIX"
    else
        as_root make uninstall PREFIX="$PREFIX"
    fi
    rm -f .installed-prefix
    DONE=yes
fi

if [ $DONE = no ]; then
    say "No encontré $NAME instalado en $PREFIX (ni como paquete)."
    say "Si lo instalaste en otro lugar: ./uninstall.sh --prefix CARPETA"
fi

# configuración y datos del usuario
if [ $PURGE = yes ]; then
    LIST=
    for d in $USER_DIRS; do
        [ -e "$d" ] && LIST="$LIST $d"
    done
    if [ -n "$LIST" ]; then
        say ""
        say "Se van a borrar estas carpetas (configuración y caché de $NAME):"
        for d in $LIST; do say "    $d"; done
        [ -z "$PURGE_NOTE" ] || say "$PURGE_NOTE"
        printf '¿Borrarlas? [s/N] '
        read -r ans
        case "$ans" in
            s|S|si|sí|y|Y|yes) rm -rf $LIST; say "Borradas." ;;
            *) say "No se borró nada." ;;
        esac
    else
        say "No hay configuración ni caché de $NAME para borrar."
    fi
fi

[ $DONE = yes ] && say "Listo: $NAME quedó desinstalado."
exit 0
