<p align="center"><img src="data/icons/hicolor/128x128/apps/elephant-logo.png" alt="Elephant" width="128"></p>

# Elephant

*Mastodon liviano para máquinas viejas.* — *A lightweight Mastodon client in
C/GTK2 for old 32-bit machines: deck columns, light and dark themes, no web
engine.*

Cliente de Mastodon nativo, escrito en C con GTK2. Muestra las columnas
lado a lado, como la vista avanzada de la web de Mastodon (Inicio,
Notificaciones, Este servidor, Federada y Explorar), pero **sin navegador**:
habla directo con la API de Mastodon y dibuja todo con widgets GTK2, sin
motor web y sin JavaScript.

Está pensado para Slackware 15.0 de **32 y 64 bits**, Debian/Ubuntu y
NetBSD, y para máquinas con poca memoria: se desarrolla en una dual Xeon
"Gallatin" (época Pentium 4, solo 32 bits), donde Firefox con Mastodon se
arrastra.

## Por qué no es un navegador

La página de Mastodon es un programa JavaScript grande que el navegador
tiene que ejecutar; eso es lo que la hace lenta en una máquina vieja.
Elephant no baja esa página: le pide al servidor solo los datos (en JSON) y
los muestra con GTK2, igual que un cliente de correo muestra los mails. Así
funcionan también Tusky en Android o Tokodon en KDE.

## Qué hace (versión 0.2.1)

**Columnas**
- **Inicio**, **Notificaciones**, **Este servidor**, **Federada** y
  **Explorar** (publicaciones en tendencia), una al lado de la otra. Se
  eligen en el menú **View**; las que ocultás no usan memoria ni red.
- **En vivo**: si el servidor lo permite (Mastodon lo permite), las
  publicaciones nuevas llegan solas, sin refrescar, también en la
  Federada. El título de la columna lleva un punto verde ● mientras está
  en vivo.
- Si no hay conexión en vivo, cada columna se actualiza cada **30
  segundos** mientras Elephant está al frente, cada **5 minutos** cuando
  está en segundo plano, y **enseguida al volver** a la ventana (las dos
  cosas se cambian en Preferencias).
- Una **barrita fina bajo el título** muestra el ciclo: se va llenando
  hasta la próxima actualización (como un reloj de arena) y un segmento
  va y viene mientras carga. En vivo es verde: igual revisa cada minuto,
  por si la conexión en vivo se perdió algo, y destella cuando llega una
  publicación.
- Si estás leyendo más abajo, lo nuevo no te mueve la columna: espera en
  un botón **"↑ 3 new posts"** arriba. Al tocarlo (o al volver arriba de
  todo) aparecen.
- Cada columna tiene su botón de actualizar y de ir arriba; **F5**
  actualiza todas. No hay barra de herramientas: el menú y el botón
  **✏️ New post** comparten una sola fila, así las columnas tienen toda la
  altura.
- "Load older posts" al final de cada columna trae las anteriores.

**Publicaciones**
- Avatar, nombre, enlaces, menciones y hashtags clicables.
- Advertencias de contenido (CW) plegadas con "Show more" y medios
  sensibles ocultos hasta hacer clic (las dos cosas se cambian en
  Preferencias).
- Imágenes en miniatura (una sola o en grilla de 2×2) con su texto
  alternativo al pasar el mouse. Si la publicación tiene varias, se abren
  todas en la **misma ventana**, con flechas a los costados (o ← →) para
  pasar de una a otra y "2 / 4" abajo. Clic para verla en el **visor propio**:
  la ventana siempre entra en la pantalla, la descripción va en un panel
  al costado con su propio scroll, la **rueda del mouse hace zoom** donde
  está el puntero y **arrastrando** se recorre la imagen. Si la imagen
  entra, se ve en su tamaño natural, sin resamplear; doble clic alterna
  entre ajustada y 100 %.
- Videos, GIF y audios se abren con **mpv** (sirve también para enlaces de
  PeerTube).
- **Emojis a color**, también banderas y emojis compuestos (👨‍👩‍👧):
  Elephant trae la fuente Noto Color Emoji y la usa solo para sí, sin
  instalarla en el sistema (Slackware no trae ninguna fuente de emojis),
  igual que RhinoChat.
- **Traducir**: las publicaciones en otro idioma tienen el enlace
  "Translate", que usa el traductor de tu servidor; "Show original" vuelve.
- Al pie de cada publicación: **↩ responder**, **↻ boost**, **❝ citar** y
  **★ favorito**, con sus contadores. Citar va aparte del boost (en la web
  de Mastodon es una pregunta después del boost): abre la ventana de
  publicación con "Quoting @autor…" y la publicación nueva muestra la
  citada debajo. Necesita un servidor con Mastodon 4.5 o más nuevo; si el
  autor no permite citas, las comillas aparecen tachadas, y si las aprueba
  a mano, la ventana lo avisa. El boost y el favorito se marcan en color cuando
  están activos y otro clic los deshace; las publicaciones solo para
  seguidores o privadas muestran 🔒 en lugar del boost, porque no se
  pueden compartir. **Responder** abre la ventana de publicación con
  "Replying to…", las menciones ya puestas (sin la tuya), la misma
  visibilidad y el mismo CW.
- Cada símbolo del pie hace la acción y **su número muestra quiénes**: el
  número de ★ abre la lista de quienes dieron favorito, el de ↻ la de
  quienes compartieron, y el de ↩ abre la conversación.
- Notificaciones con su motivo: "★ Ana favorited your post", "+ Ana
  followed you", "@ Ana mentioned you", etc.
- Ayuda visual: los **seguidores nuevos** (y pedidos de seguimiento) tienen
  el fondo levemente **verdoso**, y los **mensajes privados** levemente
  **rojizo**, en las notificaciones y en las columnas. El tono se mezcla
  con el color del tema, así que se ve bien en Sistema, Claro y Oscuro.

**Navegar sin salir de Elephant** (una ventana con **← Back**)
- **Perfiles**: clic en el avatar o el nombre de alguien, o en una
  @mención, abre su perfil como en la web: la portada con el avatar
  encima, "👋 Follows you" si te sigue, seguidores, seguidos (los dos se
  pueden ver), publicaciones y año en que se unió, la bio, los campos en
  recuadros y los botones **✉ Private mention**, **Follow / Unfollow** y
  **⋯** (mencionar, silenciar, bloquear, abrir en el navegador, copiar el
  enlace). Debajo, sus publicaciones, con "Load older posts".
- **Hashtags**: clic en un #hashtag muestra sus publicaciones (las que
  conoce tu servidor), cuántas hubo en los últimos 7 días y el botón
  **Follow hashtag**, para que aparezcan también en tu Inicio.
- **Conversaciones**: el número de respuestas abre el hilo completo, con
  lo anterior arriba, la publicación marcada con una barra violeta y las
  respuestas con sangría según a quién contestan.
- **Enlaces a publicaciones o perfiles de otros servidores** (por ejemplo
  el "RE:" de una cita): Elephant le pide a tu servidor que los busque y
  los abre adentro; si no los encuentra, van al navegador. Los enlaces
  comunes (noticias, páginas) van directo al navegador.
- **Backspace** vuelve atrás y **Esc** cierra la ventana; "Open in
  browser" abre la página en el navegador.

**Varias cuentas**
- A la derecha de ✏️ New post hay una pestaña por cuenta, con su avatar.
  La pestaña apretada es la cuenta que se ve: al cambiar, todas las
  columnas se cargan de nuevo con la otra cuenta. **Alt+1**, **Alt+2**…
  también cambian.
- **+** agrega otra cuenta (del mismo servidor o de otro). Clic derecho en
  una pestaña: cerrar la sesión de esa cuenta.
- Solo la cuenta que se ve usa memoria y red. Mientras escribís una
  publicación no se puede cambiar de cuenta, para que no salga desde la
  equivocada.

**Publicar** (botón ✏️ New post o Ctrl+N)
- Contador de caracteres con el límite de tu servidor, contando como
  Mastodon (cada enlace vale 23 y una mención de otro servidor cuenta
  solo `@nombre`).
- **Autocompletado**: al escribir `@an…` aparece una lista con las cuentas
  que coinciden, y con `#ast…`, los hashtags; se elige con las flechas y
  Enter o Tab (Esc la cierra).
- Advertencia de contenido (⚠️ CW), visibilidad (pública, pública
  silenciosa, solo seguidores o mención privada) e idioma.
- 📊 **Encuesta**: hasta 4 opciones (o lo que permita el servidor),
  duración de 5 minutos a 7 días y elección múltiple.
- 📎 **Adjuntos**: hasta 4 imágenes, videos o audios, cada uno con su
  descripción (texto alternativo), y la marca de contenido sensible.
  Elephant espera a que el servidor termine de procesar los videos.
- **Ctrl+Enter** publica; si cerrás con texto escrito, pregunta antes de
  descartarlo. Al publicar, se actualiza la columna Inicio.

**Aspecto**
- **View → Posts**: *Classic* (simple y plano, con líneas entre las
  publicaciones) o *Styled* (tarjetas redondeadas y avatares con esquinas
  redondeadas).
- **View → Colors**: *System* (tu tema GTK), *Light* y *Dark*, con los
  colores de la web de Mastodon. Cambian en el momento y no gastan memoria.
  Los íconos de actualizar e ir arriba de cada columna son propios y a
  color, así se ven con cualquier tema.

**Preferencias** (Edit → Preferences, Ctrl+,)
- **Fuente de las publicaciones** y su tamaño: cualquiera de las
  instaladas (monoespaciada, condensada, con serifa…) o la del sistema.
- Miniaturas: siempre, al hacer clic o nunca.
- Abrir los CW y mostrar los medios sensibles sin clic.
- En vivo sí o no, y cada cuánto actualizar si no hay conexión en vivo:
  con Elephant al frente (segundos) y en segundo plano (minutos).
- Cuántas publicaciones guardar por columna.
- Navegador y reproductor de video.

**Cuenta**
- Inicio de sesión con OAuth: Elephant abre la página de tu servidor, la
  autorizás y pegás el código. **Tu contraseña nunca pasa por Elephant.**
- Debería funcionar también con servidores compatibles con la API de
  Mastodon (Akkoma, Pleroma, GoToSocial), aunque se prueba primero con
  Mastodon.

La interfaz está en inglés por ahora; las traducciones (empezando por el
español) llegan en la 0.5.

Todavía faltan la búsqueda, los marcadores y votar encuestas (ver la hoja
de ruta).

## Dependencias

| | Para compilar | Recomendado |
|---|---|---|
| **Slackware 15.0** | todo viene en la instalación completa: `gtk+2`, `curl`, `json-c`, `fontconfig` (serie l) y `gcc`, `make`, `pkg-config` (serie d) | `mpv` (SlackBuilds.org) para videos y audios |
| **Debian / Ubuntu** | `build-essential pkg-config libgtk2.0-dev libcurl4-openssl-dev libjson-c-dev libfontconfig1-dev` | `mpv xdg-utils` |
| **NetBSD** (pkgsrc) | `x11/gtk2 www/curl textproc/json-c devel/pkgconf` | `multimedia/mpv` |

Para redibujar los íconos (no hace falta para compilar): `rsvg-convert`
(`librsvg` en Slackware, `librsvg2-bin` en Debian/Ubuntu).

## Instalar

### Debian / Ubuntu

```sh
git clone https://github.com/asterismo/elephant
cd elephant
./install.sh --deps        # instala con apt lo que falte, compila e instala en /usr/local
```

O a mano:

```sh
sudo apt install build-essential pkg-config libgtk2.0-dev libcurl4-openssl-dev libjson-c-dev libfontconfig1-dev mpv xdg-utils
make
sudo make install
```

### Slackware 15.0 (32 o 64 bits)

Slackware ya trae todas las dependencias, así que alcanza con compilar:

```sh
git clone https://github.com/asterismo/elephant
cd elephant
./install.sh                  # compila e instala en /usr/local
./install.sh --prefix /usr    # o en otro lugar
```

**Como paquete de Slackware** (se ve en `pkgtool` y se quita con
`removepkg`):

```sh
./install.sh --package
```

Eso usa `slackbuild/build-all.sh`: arma `elephant-0.2.1.tar.gz` con el
código, corre `slackbuild/elephant.SlackBuild` y lo instala con
`upgradepkg`. El paquete queda en `/tmp`. El SlackBuild detecta solo si la
máquina es i586/i686 (32 bits) o x86_64, y también sirve suelto, al estilo
SlackBuilds.org.

Para una Pentium 4 o una Xeon de esa época:

```sh
make CFLAGS="-O2 -march=pentium4"
sudo make install
```

### NetBSD

```sh
pkgin install gtk2 curl json-c fontconfig pkgconf mpv     # o desde pkgsrc
make
su root -c 'make install'
```

El Makefile anda con el `make` de NetBSD y con GNU make. Como NetBSD no
suele tener `xdg-open`, poné tu navegador en *Edit → Preferences* (por ejemplo
`firefox` o `palemoon`).

`install.sh` detecta el sistema y revisa las dependencias; si falta algo,
dice qué instalar. Pide la contraseña de root (con `sudo` o `su`) solo para
el paso de instalar. Elephant queda en el menú, en *Internet*, con su ícono
en todos los tamaños.

## Desinstalar

```sh
./uninstall.sh                # quita lo que instaló install.sh, make install o el paquete
./uninstall.sh --purge        # además borra tu configuración y la caché (pregunta antes)
./uninstall.sh --prefix /usr  # si lo instalaste en otro lugar
```

Si se instaló como paquete de Slackware, `uninstall.sh` usa `removepkg`
(también se puede correr `removepkg elephant` directamente). A mano:
`sudo make uninstall`, con el mismo `PREFIX` que al instalar.

`--purge` borra `~/.config/elephant` (**el acceso a tu cuenta** y las
preferencias) y `~/.cache/elephant` (las imágenes guardadas). Antes de
borrar muestra la lista y pregunta. Para cortar también el acceso desde el
servidor, usá antes *Account → Log out of this account* en cada cuenta, que revoca el permiso.

## Uso

```sh
elephant
```

1. *Account → Add account…* (o **Log in…** la primera vez), escribí tu servidor (`mastodon.social`, o tu
   dirección completa `@vos@servidor`) y **Next**.
2. Se abre la página de tu servidor: iniciá sesión, autorizá a Elephant y
   copiá el código que te muestra.
3. Pegalo en Elephant y **Log in**.

Para sumar otra cuenta, **+** al lado de las pestañas de cuenta (o
*Account → Add account…*); se cambia con un clic en la pestaña o con
**Alt+1**…**Alt+9**.

Atajos: **Ctrl+N** abre una publicación nueva, **F5** actualiza todo, **Ctrl+Home** va arriba en todas las
columnas, **Ctrl+,** abre las preferencias y **Ctrl+Q** sale.

En el visor de imágenes: **rueda** para el zoom, **arrastrar** para
moverse, **doble clic** para alternar entre ajustada y 100 %, **+** y **-**
para el zoom, **0** para el tamaño natural, **F** para ajustar y **Esc**
para cerrar.

## Memoria

Elephant está pensado para máquinas viejas con 4 GB o menos. Con las cuatro
columnas cargadas usa unos **14 MB propios** (unos 40 MB contando las
bibliotecas que comparte con las demás apps GTK2), igual en cualquier tema
y vista. Para que no crezca con el uso:

- Cada columna guarda como máximo 100 publicaciones (configurable); las más
  viejas se descartan.
- Las imágenes se decodifican ya achicadas, en hilos aparte; el avatar de
  cada persona está una sola vez en memoria aunque aparezca en muchas
  publicaciones.
- Las columnas ocultas se vacían.
- El visor guarda la imagen una sola vez (como mucho al doble del tamaño
  de la pantalla) y aplica el zoom al dibujar, sin hacer copias
  agrandadas; al cerrarlo, esa memoria vuelve al sistema.
- La fuente de emojis la lee fontconfig directo del disco y solo se
  dibujan los emojis que aparecen.
- La memoria que se libera vuelve al sistema (en glibc se fija el umbral
  de `mmap` para que los búferes de las fotos no queden retenidos).

Para comparar con Firefox:

```sh
for p in $(pgrep -f /firefox); do grep RssAnon /proc/$p/status; done | awk '{s+=$2} END {print s/1024 " MB"}'
grep RssAnon /proc/$(pgrep -x elephant)/status
```

## Archivos

| Archivo                          | Contenido                                       |
|----------------------------------|-------------------------------------------------|
| `~/.config/elephant/elephant.ini` | preferencias (se puede editar a mano)          |
| `~/.config/elephant/accounts.ini` | cuentas: servidor, token y avatar de cada una, y cuál se usa (0600) |
| `~/.cache/elephant/img/`          | imágenes y avatares bajados (se borran a los 7 días) |
| `$PREFIX/share/elephant/fonts/`   | fuente de emojis (instalada con el programa)    |

La contraseña nunca se guarda: solo el token que da el servidor, que se
revoca con *Account → Log out of this account* (o clic derecho en la
pestaña de la cuenta). Las versiones hasta la 0.1.5 guardaban una sola
cuenta en `account.ini`; la primera vez se pasa sola a `accounts.ini`.

## Probar sin servidor

`tests/mock_server.py` es un servidor de Mastodon de mentira, para probar
sin una cuenta real:

```sh
python3 tests/mock_server.py 8099 /carpeta/con/imagenes
```

Iniciá sesión en `http://127.0.0.1:8099` con el código `GOODCODE` (@santiago); con
`GOODCODE2` entra una segunda cuenta (@roland), para probar varias cuentas.

## Hoja de ruta

1. **0.3, buscar y explorar**: búsqueda (cuentas, hashtags y
   publicaciones), en Explorar las pestañas Publicaciones, Etiquetas,
   Personas y Noticias, columnas de hashtag y de lista, marcadores, ver y
   votar encuestas, mostrar las citas dentro de la publicación.
2. **0.4**: notificaciones del escritorio, filtros, emojis propios de cada
   servidor, un punto en la pestaña de las otras cuentas cuando tienen
   novedades.
3. **0.5**: ordenar columnas, traducciones de la interfaz.

Ya están: publicar, responder, boost, citar y favorito (0.1.3–0.1.5),
varias cuentas (0.1.6), y en la 0.2 el tiempo real, perfiles, hilos,
quién dio favorito y la galería de fotos.

## Ícono

Dos dibujos, en `data/icons/make_icons.py`, con las mismas reglas que los
logos de la Herd Desktop Suite (estilo GNUstep / WindowMaker: luz arriba a
la izquierda, sombra suave y contorno fino):

- **El ícono** (`elephant.svg` y PNG de 16 a 256 px): la cabeza del
  elefante en azul violáceo, para reconocerlo enseguida en la barra de
  tareas; de 16 a 32 px, con el contorno más grueso. Es el de la ventana,
  la barra de tareas, el menú y el dock.
- **El logo** (`elephant-logo.svg` y PNG de 48 a 256 px): el elefante de
  perfil sosteniendo una publicación con la trompa. Va en *Help → About* y
  en este README.

En el mismo archivo están los íconos de las acciones de cada columna
(`elephant-refresh` y `elephant-go-top`, de 16 a 32 px), propios y a color
para que se vean con cualquier tema.

Para retocarlos se edita ese archivo y se corre `make icons` (necesita
`rsvg-convert`).

## Créditos y licencia

**Elephant** — Copyright © 2026 Santiago Roland Alvarez
([@asterismo](https://github.com/asterismo)).

Código: GNU GPL v3 o posterior (ver `COPYING`).
Logo e ícono, un elefante en estilo GNUstep (`data/icons/`, dibujados en
`data/icons/make_icons.py`): CC BY-SA 4.0.
La fuente Noto Color Emoji 2.047 (`data/fonts/`, © Google) es SIL Open Font
License 1.1 (`data/fonts/OFL.txt`); es el mismo archivo que trae RhinoChat.

Elephant no es un programa oficial de Mastodon ni está relacionado con
Mastodon gGmbH; solo usa su API pública.

Del mismo autor, la **Herd Desktop Suite**: programas chicos en C/GTK2 para
máquinas viejas, como [RhinoChat](https://github.com/asterismo/rhinochat)
(XMPP), [PelicanMail](https://github.com/asterismo/pelicanmail) (correo),
[OtterNews](https://github.com/asterismo/otternews) (Usenet),
[LynxView](https://github.com/asterismo/lynxview) (imágenes),
[CrowFiler](https://github.com/asterismo/crowfiler) (archivos),
[OwlEdit](https://github.com/asterismo/owledit) (texto) y
[DogReader](https://github.com/asterismo/dogreader) (PDF).
