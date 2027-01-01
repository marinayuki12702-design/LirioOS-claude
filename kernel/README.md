# Kernel de LirioOS

Kernel propio, escrito en C y ensamblador para x86 de 32 bits. Arranca con GRUB (Multiboot) y le pide un modo gráfico de 1024x768 con 32 bits de color.

![Captura real del kernel en QEMU: ventana arrastrada con el ratón](../capturas/raton.png)

![Captura real: el explorador de archivos, dentro de la carpeta docs](../capturas/explorador.png)

![Captura real: un archivo abierto en el visor](../capturas/visor.png)

![Captura real: la galería de imágenes con miniaturas](../capturas/galeria.png)

![Captura real: una imagen abierta en el visor](../capturas/imagen.png)

![Captura real: el editor de texto escribiendo en un archivo nuevo](../capturas/editor.png)

![Captura real: la carpeta disco, leída de un disco FAT32 hecho con Linux](../capturas/disco.png)

![Captura real: un archivo creado desde el explorador y guardado en el disco](../capturas/disco_gui.png)

![Captura real: un disco en blanco formateado como FAT32 por LirioOS](../capturas/formato.png)

![Captura real: programas en modo usuario; uno termina bien y otro es detenido al tocar la memoria del kernel](../capturas/procesos.png)

![Captura real: programas cargados desde el disco, un archivo que no es ELF y un programa inexistente](../capturas/procesos2.png)

*Captura real del kernel arrancando en QEMU, generada automáticamente por el flujo de GitHub en cada cambio (carpeta `capturas/`).*

## Qué hace hoy

- Interfaz gráfica: fondo morado con olas y destellos, barra superior, iconos de escritorio, dock inferior y un terminal dentro de una ventana.
- **Ratón PS/2** con cursor propio, todo dibujado fuera de pantalla para que no parpadee:
  - arrastrar ventanas por la barra de título;
  - botones de la ventana: rojo y amarillo la esconden, verde la centra;
  - **dock con clic**: el icono del terminal lo esconde o lo trae al frente; Archivos abre el explorador y Navegador, Ajustes y Más abren una ventana "Próximamente"; aparece su nombre al pasar el ratón y un punto bajo las aplicaciones abiertas;
  - dos ventanas con orden de capas: la que pulsas pasa delante.
- **Explorador de archivos** gráfico (dock → Archivos, o el icono Inicio del escritorio): carpetas y archivos como iconos, botones Subir, Inicio y Volver, barra con la ruta, resalte al pasar el ratón y visor de texto en la misma ventana. Se abre con **doble clic** (un clic selecciona); los botones, con un clic.
- **Galería de imágenes** (Archivos → `imagenes`): miniaturas en la cuadrícula, visor con la imagen ajustada a la ventana y botones **Anterior** y **Siguiente**. Las imágenes de ejemplo (un lirio, olas con sol y un cielo de destellos) están dibujadas con código por `tools/gen_images.py` y se guardan con paleta de 256 colores.
- **Editor de texto** dentro de Archivos: **Editar** abre un `.txt`, **Nuevo** crea `nuevo.txt` (o `nuevo2.txt`…), con teclado español (ñ, tildes), Retorno y Borrar; **Guardar** escribe el archivo y **Cancelar** lo descarta. Los archivos creados o editados caben hasta 4000 bytes, se guardan en el montón del kernel y **se pierden al apagar** (el disco llegará más adelante). Con mucho texto, la vista se desplaza para mostrar el final. El cursor está siempre al final del texto: aún no hay flechas izquierda/derecha.
- **Interrupciones**: el kernel configura la tabla de interrupciones (IDT), reprograma el PIC y atiende tres: el **reloj** (PIT a 100 Hz), el **teclado** (IRQ 1) y el **ratón** (IRQ 12). Los dos últimos guardan cada byte en una cola de 256 entradas, así no se pierde ningún movimiento aunque el kernel esté dibujando; el bucle principal los procesa y, si no hay nada que hacer, duerme (`hlt`) hasta la siguiente interrupción. Se mantiene además una lectura de seguridad por sondeo, por si alguna máquina virtual no entrega una interrupción. El reloj da el doble clic, el comando `uptime` y el cursor parpadeante del editor.
- **Disco duro y FAT32** (`ata.h`, `fat.h`): el kernel busca un disco ATA (IDE) en los cuatro sitios posibles, lo lee y lo escribe sin interrupciones (PIO, LBA de 28 bits) y entiende **FAT32**. Si el disco tiene un volumen FAT32, aparece la carpeta **`disco`** en la raíz, tanto en Archivos como en el terminal (`cd disco`, `ls`, `cat`). Puedes leer archivos, **crearlos y editarlos** (Archivos > Nuevo / Editar > Guardar, con los datos guardados de verdad), crear carpetas con `mkdir`, borrar con `rm` y ver el estado con `disco`. Un disco nuevo se prepara con **`formatear si`**, que escribe un FAT32 completo (sector de arranque y su copia, FSInfo, dos tablas FAT y raíz). Límites: nombres cortos 8.3 en mayúsculas (los nombres largos de otros sistemas se ven con su nombre corto `docume~1.txt`), sin fechas de acceso reales salvo la del reloj de la máquina, archivos de hasta 4000 bytes en el editor y sin imágenes en el disco todavía. Las escrituras llegan al disco antes de volver (no hay caché de escritura); aun así, no apagues en mitad de un guardado.
- **Gestión de memoria** (`mem.h`): lee el mapa de memoria que entrega GRUB, lleva un bit por cada página física de 4 KiB (reservando los primeros MiB, el kernel y las estructuras de arranque) y reserva un **montón** de hasta 8 MiB con `kmalloc` / `kfree` (primer hueco libre, partición de bloques y unión de vecinos libres). El sistema de archivos ya no usa huecos fijos: guarda rutas y textos en ese montón y los libera al reescribirlos. El comando `mem` muestra la RAM total, libre, el montón y el mapa de GRUB.
- Teclado **en español**: ñ, Ñ, ç, ¿ ¡, tildes y diéresis con las teclas muertas, Shift, Bloq Mayús, AltGr (`@ # | ~ { } [ ] \`) y flechas arriba/abajo para repetir comandos.
- Sistema de archivos **en memoria** (ramfs) con carpetas y archivos escribibles: `bienvenida.txt`, `docs/`, `notas/` e `imagenes/`.
- Terminal con `ayuda`, `ls [carpeta]`, `cd <carpeta>` (`..` y `/` también), `pwd`, `cat <archivo>`, `echo`, `date` (reloj de la máquina), `uptime`, `mem`, `disco`, `formatear si`, `mkdir`, `rm`, `whoami`, `uname`, `limpiar`, `reiniciar` y `apagar`. Si te equivocas de comando, sugiere el correcto; los comandos de Linux (`sudo`, `apt`…) explican que LirioOS no es Linux.

## Archivos

| Archivo | Contenido |
|---------|-----------|
| `boot.asm` | Cabecera Multiboot (pide el modo gráfico) y punto de entrada |
| `kernel.c` | Teclado, ratón, ramfs, terminal y arranque |
| `gui.h` | Dibujo: pantalla, fondo, dock, ventanas, consola, cursor, ratón y explorador |
| `io.h` | Puertos de entrada/salida del procesador |
| `ata.h` | Controlador de disco ATA (IDE) por PIO |
| `fat.h` | Sistema de archivos FAT32: montar, leer, escribir, carpetas, borrar y formatear |
| `proc.h` | Modo usuario: GDT y TSS, paginación, espacios de memoria por programa, excepciones, llamadas al sistema (`int 0x80`) y lanzador de programas |
| `elf.h` | Lector y verificador de ejecutables ELF de 32 bits |
| `progs.h` | Programas de usuario incluidos en el kernel (generado por `tools/embed.py`) |
| `mem.h` | Mapa de memoria, páginas físicas y montón (`kmalloc`/`kfree`) |
| `fs.h` | Sistema de archivos en memoria (carpetas y archivos, editables, guardados en el montón) |
| `images.h` | Imágenes de ejemplo (generado por `tools/gen_images.py`, no editar a mano) |
| `font.h` | Fuente 8x16 Latin-1 generada a partir de DejaVu Sans Mono (licencia libre) |
| `gui_preview.c` | Genera una imagen del escritorio en un PC normal |

## Programas, modo usuario y multitarea (0.16)

El kernel ya puede ejecutar programas **fuera del kernel**, en el anillo 3 del procesador. Cada programa recibe su propia memoria privada (0x40000000-0x403FFFFF) mediante paginación y no puede leer ni escribir la del kernel: si lo intenta, el procesador lanza una excepción y el kernel lo detiene sin caerse (`ejecutar falla` lo demuestra). Los programas son ejecutables **ELF de 32 bits**, el mismo formato que usa Linux.

- `programas` lista los programas incluidos (`hola`, `falla`, `contar`, `bucle`, `notas`, `pintar` y `reloj`, código en `user/`).
- `ejecutar hola` ejecuta uno incluido; `ejecutar disco/hola.elf` carga un `.elf` de la carpeta `disco`.
- Llamadas al sistema (`int 0x80`, número en `eax`, argumentos en `ebx`/`ecx`/`edx`): 1 `salir`, 2 `escribir`, 3 `ticks`, 4 `dormir`, 5 `pid`, 6 `leer_tecla`, 7 `leer_archivo`, 8 `escribir_archivo`, 9 `pedir_memoria` (sbrk). Los programas se escriben sin libc con `user/lirio.h`; mira `user/hola.c`.
- Para crear uno nuevo: añade `user/miprograma.c`, ejecuta `make progs` dentro de `kernel/` y vuelve a compilar el kernel.

**Multitarea:** `ejecutar` lanza el programa **en segundo plano** y el terminal queda libre. Se pueden tener hasta 7 a la vez. El temporizador (100 veces por segundo) reparte el procesador por turnos entre los programas y el escritorio (que es el proceso 0), así que un programa que no para nunca (`ejecutar bucle`) no congela nada. `ps` lista los programas en marcha y `matar <pid>` detiene uno. Mientras un programa está dentro del kernel (una llamada al sistema) no se le quita el procesador, así los datos del kernel no se corrompen; al dormirse (`dormir`) sí cede el turno. `ejecutar contar` dos veces muestra dos contadores mezclados.

![Captura real: bucle, dos contadores y el escritorio funcionando a la vez](../capturas/multi1.png)

![Captura real: el ratón y el teclado siguen respondiendo mientras bucle da vueltas](../capturas/multi2.png)

![Captura real: matar detiene el programa](../capturas/multi3.png)

**Teclado, archivos y memoria:** un programa que llama a `leer_tecla` recibe el teclado en lugar del terminal (Esc lo detiene). Puede leer y escribir archivos, también del disco, y pedir memoria al sistema. `ejecutar notas` lo demuestra: pide una nota, la guarda en `disco/notas.txt` y la vuelve a leer.

![Captura real: el programa notas lee el teclado, guarda en el disco y lee de vuelta](../capturas/procesos3.png)

**Ventanas gráficas:** un programa puede abrir ventanas propias en el escritorio, con su marco, que se arrastran, se ponen delante al hacer clic y se cierran con el botón rojo (eso detiene al programa). El programa dibuja en su superficie con `ventana_rect` y `ventana_texto`, la enseña con `ventana_mostrar` y recibe el teclado y el ratón como eventos (`ventana_evento`). Mira `user/pintar.c` (un programa de pintar) y `user/reloj.c`.

![Captura real: dos programas con ventana propia a la vez, pintar y reloj](../capturas/ventanas.png)

![Captura real: tras pulsar Esc en pintar solo queda el reloj](../capturas/ventanas2.png)

**Explorador de archivos como programa:** el explorador que abre el icono "Inicio" y el dock es `user/archivos.c`, un programa de usuario con ventana propia (carpetas, visor de texto con editor, visor de imágenes, archivo nuevo, también en el disco). El comando `explorador clasico` vuelve al que está dentro del kernel y `explorador programa` al normal.

![Captura real: el explorador de archivos como programa de usuario](../capturas/archivos1.png)

![Captura real: dentro de una carpeta](../capturas/archivos2.png)

![Captura real: visor de texto](../capturas/archivos3.png)

![Captura real: visor de imágenes](../capturas/archivos4.png)

Límites: solo se usa el primer GiB de RAM y los programas son estáticos (sin librerías dinámicas). Esto no es todavía compatibilidad con Linux ni con `.exe`: los programas tienen que estar hechos para las llamadas de LirioOS.

## Red (0.17) y TCP/HTTP (0.18)

Primera etapa de la red, todo escrito desde cero en `net.h`:

- **PCI**: el kernel recorre el bus y `pci` lista los dispositivos.
- **Tarjeta Intel e1000** (la de QEMU y la "Intel PRO/1000 MT Desktop" de VirtualBox), con anillos de envío y recepción propios, por sondeo.
- **Ethernet, ARP, IPv4, ICMP, UDP, DHCP y DNS**. Al arrancar pide una dirección por DHCP.
- **TCP** (0.18): cliente con conexión, reenvío de lo perdido y cierre ordenado, y un cliente **HTTP/1.0**: `http <equipo>[:puerto][/ruta]` descarga una página y muestra el texto (sin HTTPS todavía).
- Comandos: `red` (estado), `pci`, `dhcp`, `ping <ip o nombre>`, `resolver <nombre>`, `http`.

En VirtualBox: Configuración, Red, Adaptador 1, NAT, y en Avanzadas el tipo **Intel PRO/1000 MT Desktop**. Con otra tarjeta, `red` dice que no hay ninguna compatible.
Encima de esto está el navegador (0.19). HTTPS: ver más abajo.

## Navegador (0.19)

El icono del globo del dock abre el **Navegador**, un programa de usuario con su propia ventana (`user/navegador.c`):

- Barra de dirección (escribe y Enter), botones Atrás e Inicio, barra de estado que enseña el destino del enlace bajo el ratón.
- Pinta HTML sencillo: títulos, párrafos, listas, enlaces (clic), negritas, preformateado, líneas, entidades (`&amp;`, `&eacute;`, `&#241;`...) y el título de la página. Ignora `script`, `style` y comentarios. Imágenes, formularios y colores CSS (ver más abajo).
- Sigue redirecciones (301/302/303/307/308), resuelve enlaces relativos y muestra errores en la propia página.
- Desplazamiento con flechas arriba/abajo o con la barra de la derecha.
- Descarga con la llamada **18 `red_http(url, buf, max, &[estado, inicio_cuerpo])`**: espera sin congelar el escritorio (el proceso se duerme mientras llegan los paquetes). Solo hay una operación de red a la vez; si otra la usa, devuelve "ocupada".
- Funciona con `http://` y `https://` (ver más abajo).

## Imágenes (0.21)

`user/imagen.h` (decodificadores propios, sin librerías) lee **PNG** (todas las profundidades y tipos de color, con transparencia mezclada con el fondo; sin entrelazado) y **JPEG** base (secuencial, Huffman, gris o color, cualquier submuestreo, reinicios; sin progresivo). Las imágenes se reducen al decodificar (promedio por bloques), así que una foto grande cabe. Se comprobó contra PIL: PNG idéntico píxel a píxel; JPEG con ~2/255 de error medio (el reescalado de color es por vecino más cercano).
El navegador pinta primero el texto con un hueco por imagen (usa `width`/`height` si los hay), descarga hasta 10 imágenes una a una y recompone la página tras cada una. Si una falla o no se entiende, se queda su texto `alt`.
Nueva llamada **19 `ventana_pixeles(id, x<<16|y, ancho<<16|alto, píxeles)`** (máx. 640x480) y el búfer de `red_http` sube a 512 KB.
**Límites:** PNG de más de ~1,6 MB descomprimidos y anchos de más de 4096 se descartan; imágenes `data:`, SVG, GIF y WebP no se muestran; máx. 10 por página.

## Formularios y CSS básico (0.22)

- **Formularios:** `<form action method>` con `<input>` de texto, búsqueda, contraseña (se ve con asteriscos), enviar/botón y ocultos. Clic en un campo para escribir (Enter envía) o clic en el botón. Tab salta al siguiente campo. Se envía por **GET** o **POST** (valores codificados con %XX; el POST sigue la redirección como GET). Sin casillas, listas desplegables, áreas de texto ni subida de archivos.
- **CSS básico:** `color` y `background`/`background-color` desde `<style>` (selectores simples: etiqueta, `.clase`, `#id`, listas con coma), desde `style="..."`, `<font color>` y `bgcolor`/`text` de `<body>`. Colores `#rgb`, `#rrggbb`, `rgb()` y unos 24 nombres. Fondo oscuro → texto claro automático. Sin selectores compuestos, márgenes, tamaños, flotados ni `position`.

## Tablas (0.23)

`<table>`, `<tr>`, `<td>`, `<th>`: columnas del mismo ancho (según la fila con más celdas), el texto se parte dentro de la celda y cada fila es tan alta como su celda más alta. Las tablas anidadas se aplanan en la celda. Sin bordes, `colspan`/`rowspan` ni anchos propios.

## POST y cookies (0.24)

La llamada 18 acepta en `edi` un bloque `[cuerpo POST, largo, cabeceras extra]` (todo 0 = GET): el kernel arma `POST` con `Content-Type` y `Content-Length` (máx. 1500 bytes de cuerpo) y añade las cabeceras (cookies). El navegador guarda hasta 16 cookies por equipo (`Set-Cookie`, `Max-Age=0` o valor vacío las borra) y las envía en cada petición a ese mismo equipo. Sin caducidad, dominio, ruta ni atributo `Secure`; las imágenes no envían cookies.

## Certificados verificados (0.25)

`pubkey.h`: SHA-384/512, enteros grandes (Montgomery), RSA (PKCS#1 v1.5 y PSS, 1024–4096 bits) y ECDSA con P-256/P-384. `x509.h`: lector DER, cadena hasta una raíz, fechas (con un día de margen), nombre del servidor (`subjectAltName` DNS con comodín de una etiqueta, o IP) y comprobación de que los intermedios son CA. `rootstore.h` (generado con `tools/mkroots.py` a partir de las raíces de Mozilla, 116 certificados RSA y ECDSA) es el almacén de confianza. TLS además comprueba la **firma del intercambio de claves** con la clave del certificado, así que quien no tenga la clave privada no puede hacerse pasar por el servidor.
Si algo falla, la conexión se corta y el navegador muestra "Conexión no segura" con la razón y un enlace "Continuar de todos modos (inseguro)" (solo esa petición, sin imágenes). La llamada 18 devuelve -11..-17 (10 + motivo) y acepta un indicador en la 4ª palabra del bloque de `edi`.
**Límites:** sin revocación (CRL/OCSP), sin restricciones de nombre ni de longitud de camino, claves RSA de 1024–4096 bits, ECDSA solo P-256/P-384, firmas de certificado solo SHA-256/384/512 (nada de SHA-1), y el reloj de la máquina debe estar en hora. Para regenerar el almacén: `pip install cryptography certifi` y `python3 tools/mkroots.py`.

## HTTPS (0.20)

`crypto.h` y `tls.h`, escritos desde cero, dan **TLS 1.2** como cliente: intercambio de claves ECDHE con la curva X25519 y cifrado AES-128-GCM (`TLS_ECDHE_RSA/ECDSA_WITH_AES_128_GCM_SHA256`). SHA-256, HMAC, AES, GCM y X25519 están comprobados contra Python (`cryptography`) y el vector oficial de la RFC 7748, y el cliente completo contra servidores `openssl s_server` con certificados RSA y EC (300 KB descargados).
`http https://equipo/ruta` y el navegador ya abren páginas https.

**Límites importantes (en serio):**
- **No se verifica el certificado del servidor.** La conexión va cifrada y protegida contra manipulación, pero alguien que se haga pasar por el servidor no sería detectado. Hacen falta cadenas de certificados X.509, RSA/ECDSA y un almacén de certificados raíz. No metas contraseñas.
- Solo TLS 1.2 (no 1.3). Muchas webs aceptan 1.2, pero algunas solo hablan 1.3.
- Solo estos cifrados; el generador de números aleatorios es flojo (contador de ciclos y reloj).

## Compilar y probar

```
make          # genera lirioos-kernel.bin
make iso      # genera LirioOS-kernel.iso (necesita grub-mkrescue y xorriso)
make run      # arranca la ISO en QEMU, si lo tienes instalado
```

Sin instalar nada, ejecuta el flujo **Compilar kernel de LirioOS** en la pestaña Actions y descarga `LirioOS-kernel-iso`.
Para probarlo en VirtualBox: máquina nueva "Other/Unknown" con esa ISO en la unidad óptica. La pantalla debe quedar en 1024x768.
Para probar el disco: en Almacenamiento añade un **disco duro** nuevo (VDI, unos 64 MiB bastan) al controlador **IDE (PIIX4)**. Al arrancar el kernel lo detecta; escribe `formatear si` una vez y ya tendrás la carpeta `disco`. Un disco FAT32 hecho en otro sistema también vale.

`tools/check_fat32.py imagen.img -t` es un verificador independiente de imágenes FAT32 (lo usa el CI para comprobar lo que escribe el kernel).

## Hoja de ruta

1. Más aplicaciones reales (el explorador, el visor de imágenes y el editor ya existen): reproductor, ajustes.
2. Mover las apps del escritorio (explorador, visor, editor) a programas de usuario con ventana, y más llamadas al sistema (texto en cualquier tamaño, imágenes, portapapeles).
3. Más adelante, y mucho más grande: TCP/HTTP y navegador sobre la red, audio, USB (cámara) y compatibilidad con programas de Linux.

## JavaScript (0.26)
Motor propio en `user/js.h` (sin librerías; probado contra Node): var/let/const, funciones, flechas, closures, objetos, arrays, plantillas, spread,
destructuración, try/catch/finally, switch, bucles, `?.`/`??`, Math, JSON, String/Array/Object. Sin clases, async/promesas, regex, getters/setters.
El navegador (`user/navjs.h`) ejecuta `<script>` (en línea y `src`), `document.getElementById/querySelector`, `textContent`/`innerHTML`/`value`,
`onclick` y `addEventListener('click')`, `<button>`, `setTimeout/setInterval`, `alert/confirm`, `document.write`, `location`. El DOM es el propio HTML editado.

## Navegador: anclas (0.26)
Los enlaces `#id` (y `pagina#id`) desplazan la página hasta el elemento con ese `id`/`name`; `#` vuelve arriba. La página de error de certificado ya muestra la dirección intentada en la barra.

## Navegador: bordes de tabla (0.26)
`<table border=1>` dibuja el borde de cada celda.

## Navegador: pestañas (0.26)
Hasta 4 pestañas: casillas `1 2 3 +` abajo a la derecha. Cada pestaña recuerda su dirección y su desplazamiento; al cambiar se vuelve a cargar la página.

## Navegador: guardar páginas (0.26)
El botón `Gd` (abajo a la derecha) guarda el HTML de la página en `/disco/paginaN.html` (hace falta un disco con formato).

## TLS 1.3 (0.27)
Además de TLS 1.2, el navegador negocia TLS 1.3 (TLS_AES_128_GCM_SHA256, x25519). Se verifica la cadena de certificados y el CertificateVerify (RSA-PSS o ECDSA) igual que antes.
Sin HelloRetryRequest, sin ChaCha20 ni AES-256, sin reanudación de sesión, sin KeyUpdate (si el servidor lo pide, la conexión se cierra).

## Sonido (0.28)
Controlador Intel AC'97 (`kernel/audio.h`): comandos `sonido` (tono de 440 Hz) y `reproducir /disco/x.wav` (WAV PCM 8/16 bits, mono/estéreo, remuestreado a 48 kHz). En VirtualBox hay que elegir el controlador de audio "ICH AC97". Verificado en QEMU capturando la salida.

## Reproductor de vídeo (0.28)
Programa `video` (`ejecutar video`): reproduce `/disco/video.avi` (AVI con fotogramas Motion-JPEG, hasta 3 MiB) con el decodificador JPEG propio, y `/disco/video.wav` como sonido si existe. Esc sale, Espacio reinicia. Nuevas llamadas: 20 `sonido_wav(ruta)` y 21 `leer_archivo_grande(ruta, buf, max)`. Crear un vídeo de prueba: `ffmpeg -i x.mp4 -vf scale=320:-2 -r 10 -c:v mjpeg -q:v 6 -an video.avi` y `ffmpeg -i x.mp4 -vn -ar 22050 -ac 1 video.wav`.

## Audio y vídeo en el navegador (0.28)
`<audio src>`, `<video src>` y `<source src>` aparecen como enlaces [Audio]/[Video]. Abrir una dirección con tipo `audio/*` (WAV PCM, hasta ~115 KB) la guarda en `/disco/sonido.wav` y la reproduce; con tipo `video/*` guarda `/disco/video.avi` para `ejecutar video`. `escribir_archivo` admite hasta 3 MiB en el disco.

Vídeo dentro del navegador: una dirección con tipo `video/*` (AVI Motion-JPEG de hasta ~115 KB, unos segundos a poca resolución) se reproduce en la propia ventana del navegador (Esc para parar); si no se puede, se guarda en `/disco/video.avi`.

Vídeo por trozos: si el AVI es más grande que el búfer, el navegador lo lee con peticiones `Range` (trozos de ~100 KB) y lo reproduce a medida que llega, sin límite de tamaño (el servidor debe admitir `Range`; la mayoría lo hacen). Probado con un AVI de 447 KB contra un servidor con Range.

Sonido del vídeo en el navegador: al reproducir `x.avi` por trozos, el navegador busca `x.wav` en la misma carpeta (WAV PCM 16 bits, 8–48 kHz, mono o estéreo), lo lee también por trozos con `Range`, lo remuestrea a 48 kHz y lo envía al anillo de sonido del núcleo (llamadas 22 `audio_empujar` y 23 `audio_fin`). Probado: 8 s de vídeo con un tono de 440 Hz, sin cortes.
