#!/bin/sh
# build-all.sh - arma e instala Elephant como paquete de Slackware 15.0
# (32 o 64 bits). Slackware 15.0 ya trae todas sus dependencias.
#
#   sh slackbuild/build-all.sh
#
# Hay que correrlo como root. Lo usa ./install.sh --package.
# Arma elephant-VERSION.tar.gz con el código de esta carpeta, corre
# elephant.SlackBuild e instala el paquete con upgradepkg --install-new.
# El paquete queda en $OUTPUT (por defecto /tmp).

set -e
cd "$(dirname "$0")"
SB=$(pwd)
TOP=$(dirname "$SB")
APP=elephant

[ "$(id -u)" -eq 0 ] || { echo "build-all.sh: hay que correrlo como root" >&2; exit 1; }
[ -x /sbin/makepkg ] || { echo "build-all.sh: esto es para Slackware (falta /sbin/makepkg)" >&2; exit 1; }

OUTPUT=${OUTPUT:-/tmp}
TMP=${TMP:-/tmp/SBo}
export OUTPUT TMP
mkdir -p "$OUTPUT" "$TMP"

VERSION=$(sed -n 's/.*ELEPHANT_VERSION *"\([^"]*\)".*/\1/p' "$TOP/src/common.h")
export VERSION

# el código, sin lo compilado ni el historial de git
STAGE=$(mktemp -d)
mkdir "$STAGE/$APP-$VERSION"
( cd "$TOP" && tar cf - --exclude=.git --exclude='*.o' --exclude="./$APP" \
      --exclude=.installed-prefix --exclude='slackbuild/*.tar.gz' . ) \
    | ( cd "$STAGE/$APP-$VERSION" && tar xf - )
( cd "$STAGE" && tar czf "$SB/$APP-$VERSION.tar.gz" "$APP-$VERSION" )
rm -rf "$STAGE"

( cd "$SB" && sh ./$APP.SlackBuild )
P=$(cd "$SB" && PRINT_PACKAGE_NAME=1 sh ./$APP.SlackBuild)
/sbin/upgradepkg --install-new --reinstall "$OUTPUT/$P"
