---
title: La máquina
description: Qué hay dentro de una PlayStation, cómo están conectadas sus partes y cuánto le cuesta a la CPU acceder a cada una.
image: img/tour.png
translated_from: 58d7080
native_reader: pending
---

<p class="book-chapter">Capítulo 1</p>

# La máquina

Una PlayStation tiene un solo procesador que puedas programar. Ejecuta un único programa, el tuyo, a algo menos de 34 millones de ciclos por segundo.[^clock] No hay un sistema operativo que reparta el tiempo a tus espaldas, ni un segundo núcleo, ni un driver gráfico. Todo lo demás que hay en la placa son dispositivos que tu programa configura y maneja.

Por eso la máquina es lo bastante pequeña como para conocerla entera. Este capítulo da una visión de conjunto: qué hay en la placa, cómo están conectadas las partes y cuánto se tarda en acceder a cada una. Esos tiempos explican muchas de las decisiones de diseño de los juegos de PlayStation, y también del resto de este libro.

[^clock]: 33.8688 MHz, que son 768 veces los 44 100 Hz de la frecuencia de muestreo de un CD de audio. Consulta [Video Clock](https://psx-spx.consoledev.net/dev/ps1/gpu/timings/#video-clock).

## Qué hay en la placa

Los chips intercambian datos por un **bus**, un conjunto de líneas eléctricas que comparten. El ancho de un bus es el número de bits que viajan a la vez. Esta es la consola completa, con sus buses:

<figure markdown="0">
--8<-- "machine.svg"
<figcaption>La consola, tal como la ve tu programa. Las partes verdes están en buses anchos y rápidos. Las naranjas comparten un solo bus, estrecho y lento.</figcaption>
</figure>

Fíjate primero en el centro del dibujo. El chip que todo el mundo llama CPU contiene [mucho más que un procesador](https://psx-spx.consoledev.net/dev/ps1/cpu/cpuspecifications/). Junto al núcleo están:

- el **GTE** (*geometry transformation engine*), que hace los cálculos con matrices y vectores para el 3D;
- el **MDEC** (*motion decoder*), que descomprime video;
- el **controlador de DMA**, que copia datos entre la memoria y los dispositivos. DMA significa *direct memory access*, acceso directo a memoria: los datos se copian sin que el núcleo tenga que mover cada palabra;
- tres **temporizadores**, que cuentan ciclos;
- el **controlador de interrupciones**, que recoge las señales de los dispositivos;
- dos **puertos serie**, uno para los mandos y las Memory Cards y otro para el cable que une dos consolas.

Fuera de ese chip hay otras cuatro partes, sin contar la memoria. La **GPU** dibuja y genera la señal de video. La **SPU**, la unidad de procesamiento de sonido, reproduce muestras y las mezcla. El controlador del **CD-ROM** maneja el lector. La **ROM de la BIOS** guarda el código que se ejecuta al encender la consola. Los modelos más antiguos tienen además un **puerto de expansión** en la parte trasera, que los juegos casi nunca usan.

Queda la memoria, que son tres bloques grandes:

| Memoria | Tamaño | Pertenece a |
|---|---|---|
| RAM principal | 2 MB | la CPU |
| VRAM, o RAM de video | 1 MB | la GPU |
| RAM de sonido | 512 KB | la SPU |

Tu código y tus variables están en la RAM principal. La CPU [no puede direccionar las otras dos](https://psx-spx.consoledev.net/dev/ps1/system/memorymap/#additional-memory-not-mapped-to-the-cpu-bus), así que no existe ningún puntero a un píxel. Para poner una textura en la VRAM se la envías a la GPU, y para poner una muestra en la RAM de sonido se la envías a la SPU.

## Todo es una dirección

Entonces, ¿cómo habla un programa con un dispositivo? Leyendo y escribiendo en direcciones que, en vez de memoria, tienen detrás un dispositivo.

Cada dispositivo tiene unos cuantos **registros**: pequeñas casillas con direcciones fijas. Leer una de esas direcciones es hacerle una pregunta al dispositivo. Escribir en ella es darle una orden. La GPU, por ejemplo, [solo tiene dos](https://psx-spx.consoledev.net/dev/ps1/gpu/i-o-ports-dma-channels-commands-vram/#gpu-io-ports-0x1f801810-0x1f801814), y por ellos ha pasado todo lo que se ha dibujado alguna vez en una PlayStation.

El [mapa de memoria](https://psx-spx.consoledev.net/dev/ps1/system/memorymap/#memory-map) es corto:

| Dirección | Quién responde |
|---|---|
| `0x00000000` | La RAM principal. Los primeros 64 KB son de la BIOS. |
| `0x1f000000` | El puerto de expansión |
| `0x1f800000` | El scratchpad, 1 KB de memoria muy rápida dentro del chip de la CPU |
| `0x1f801000` | Los registros de los dispositivos |
| `0x1fc00000` | La ROM de la BIOS |

Este mapa aparece tres veces en el espacio de direcciones: en `0x00000000`, en `0x80000000` y en `0xa0000000`. El mismo byte de la RAM principal responde en `0x00010000`, en `0x80010000` y en `0xa0010000`. Lo que cambia es cómo trata la CPU cada acceso:

- En las dos primeras copias, el código pasa por la caché de instrucciones, una memoria pequeña y rápida que guarda el código ejecutado hace poco. Los programas suelen ejecutarse en `0x80010000`, justo después de los 64 KB de la BIOS.
- En la tercera, los accesos no pasan ni por la caché ni por ninguna cola. Es la que hay que usar para los registros de los dispositivos. En las dos primeras, la CPU puede [poner las escrituras en una cola](https://psx-spx.consoledev.net/dev/ps1/system/memorymap/#write-queue) y seguir adelante, así que una lectura posterior puede adelantarlas, y al dispositivo le llegarían los accesos en un orden distinto del que escribiste.

Por eso el segundo registro de la GPU, que según la tabla sería `0x1f801814`, aparece como `0xbf801814` en el código de más abajo. El scratchpad es la excepción: [no existe en la tercera copia](https://psx-spx.consoledev.net/dev/ps1/system/memorymap/#memory-mirrors), así que conserva su dirección corta.

En C++, un registro es una referencia `volatile` a una dirección fija. `volatile` le dice al compilador que todas las lecturas y escrituras tienen que hacerse de verdad, y en el orden en que las escribiste:

```cpp
--8<-- "examples/tour/tour.cpp:timer"
```

Este es uno de los tres temporizadores. Si escribes 0 en `s_timerMode`, el temporizador cuenta los ciclos de la CPU uno por uno. Si después lees `s_timerCount` dos veces, obtienes dos números distintos, porque sigue contando solo. psyqo reúne los registros más habituales en el espacio de nombres `psyqo::Hardware`. Por dentro son el mismo tipo de referencia.

## Cuánto cuesta una lectura

Con ese temporizador ya puedes responder a una pregunta: ¿cuánto se tarda en leer un valor de cada parte de la máquina?

De eso se encarga el programa de este capítulo. Lo primero es la lista de lo que va a leer. Los elementos que llevan «status» (estado) en el nombre son registros que dicen qué está haciendo un dispositivo. Aquí solo nos interesa lo que tardan en responder.

```cpp
--8<-- "examples/tour/tour.cpp:stops"
```

Después lee el temporizador, hace 32 lecturas seguidas y vuelve a leer el temporizador:

```cpp
--8<-- "examples/tour/tour.cpp:measure"
```

La parte central de la macro está en ensamblador, porque queremos exactamente 32 lecturas y nada más. `lbu`, `lhu` y `lw` son las instrucciones de la CPU que cargan 8, 16 y 32 bits. `.rept 32` escribe la instrucción 32 veces, y así no hay que pagar por un bucle. Las dos líneas siguientes le dicen al compilador que `%0` es la variable `value`, que recibe el resultado, y que `%1` es `address`.

El caso `None` no lee nada. Mide lo que se tarda en leer el propio temporizador, para restarlo después.

<figure markdown="0">
--8<-- "read-costs.svg"
<figcaption>Ciclos de CPU por lectura, medidos con este programa. La línea discontinua marca el coste después de que la BIOS haya leído un disco.</figcaption>
</figure>

**El scratchpad cuesta un ciclo.** Está pegado al núcleo y no hay nada más rápido, pero solo tiene 1 KB.

**La RAM principal cuesta siete.** Esto sorprende a quien viene de máquinas modernas, donde una caché de datos oculta casi todo el coste de la memoria. Esta CPU tiene caché para las instrucciones, pero [no para los datos](https://psx-spx.consoledev.net/dev/ps1/cpu/cpuspecifications/#load-timing). Cuando tu código hace una lectura detrás de otra, cada una espera a la RAM.

**Los registros que están dentro del chip de la CPU cuestan cinco**, y los de la GPU también. Pasan por más lógica que el scratchpad, pero por ningún chip lento. Preguntarle algo a la GPU es más barato que leer una variable.

**Todo lo naranja es lento.** La SPU, el controlador del CD-ROM y la ROM de la BIOS comparten el [bus del sistema](https://psx-spx.consoledev.net/dev/ps1/pinouts/cpu-pinouts/), que tiene 16 bits de ancho y [se ajusta a la velocidad de cada chip](https://psx-spx.consoledev.net/dev/ps1/system/memorycontrol/). La ROM solo tiene 8 bits de ancho, así que una lectura de 32 bits tiene que reunir cuatro bytes, uno detrás de otro.

¿Por qué hay dos números para cada parte naranja? Porque la BIOS [cambia los tiempos de ese bus cuando lee un disco](https://psx-spx.consoledev.net/dev/ps1/system/memorycontrol/#1f80101ch-dev8-delaysize-usually-00070777h-128-bytes-8bit-bus), y los deja cambiados. El número más bajo es el que obtienes cuando el programa llega a la consola por otro camino, por ejemplo por un cable serie. Tu juego arrancará desde un disco, así que cuenta con el más alto.

La placa tiene, por tanto, dos lados. El rápido lo forman la RAM principal y la GPU, cada una con su propio bus de 32 bits. El lento, todo lo que cuelga del bus del sistema. En el lado rápido, las imágenes y la geometría pueden pasar de la RAM a la GPU en cada fotograma. El sonido y los datos del disco van más despacio, y por eso los juegos los cargan con antelación.

La línea corta que une el CD-ROM y la SPU en el dibujo es la de la música: cuando suena directamente desde el disco, va [del controlador del CD-ROM a la SPU](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromdrive-overview/) por una conexión propia, sin ocupar ningún bus.

## Mover datos sin la CPU

Una consola NTSC, como las que se vendían en Japón y en América, muestra unas 60 imágenes por segundo. Cada imagen dura 263 líneas de [2152.5 ciclos](https://psx-spx.consoledev.net/dev/ps1/gpu/timings/#horizontal-timings), así que tu programa tiene unos 566 000 ciclos para preparar la siguiente. Una consola PAL, la europea, muestra 50 imágenes por segundo y deja más tiempo para cada una. Veamos en qué se pueden ir esos ciclos.

Una imagen completa de 320 por 240 a 16 bits por píxel son 38 400 palabras de 32 bits. Supón que la CPU la copia de la RAM principal a la GPU. Solo en leerla se van 7 ciclos por palabra, 268 800 en total: casi la mitad de lo que dura un fotograma.

Para eso está el controlador de DMA. Le das una dirección, una longitud y un sentido, y hace la copia por su cuenta, a [17 ciclos por cada 16 palabras](https://psx-spx.consoledev.net/dev/ps1/system/dmachannels/#dma-transfer-rates). Copiar la misma imagen lleva así 40 800 ciclos, si la GPU puede seguir ese ritmo. El DMA es más rápido porque lee la RAM en tramos largos, mientras que la CPU tiene que hacer una petición nueva para cada palabra. Los dispositivos más lentos, como el lector de CD del capítulo 9, tardan más por palabra.

No sale gratis. Mientras una transferencia ocupa el bus, la CPU [solo puede seguir trabajando con lo que no pasa por él](https://psx-spx.consoledev.net/dev/ps1/system/dmachannels/#cpu-operation-during-dma): el código que ya está en la caché de instrucciones, el scratchpad y el GTE. Si lee la RAM principal o el registro de un dispositivo, tiene que esperar. Pero la mayoría de las transferencias se dividen en bloques, con una pausa después de cada uno mientras el dispositivo procesa lo que ha recibido. En esas pausas, la CPU tiene el bus para ella sola.

Por eso los programas de PlayStation se organizan de esta manera: la CPU prepara una tanda de trabajo en la RAM principal, inicia una transferencia de DMA y aprovecha las pausas para preparar la tanda siguiente. En el capítulo 5 lo harás con los comandos de dibujo. Las texturas y el sonido también viajan por DMA, en los capítulos 6 y 10, aunque allí los programas esperan a que termine cada transferencia.

## Saber cuándo ha terminado algo

Tienes un procesador, un programa y varios dispositivos que trabajan a la vez. ¿Cómo sabes que ha terminado una transferencia, o que ha llegado un dato del disco?

Puedes preguntar una y otra vez, leyendo un registro de estado en un bucle. Eso se llama **polling**, o sondeo. Mientras tanto, la CPU no puede hacer nada más.

O puede avisarte el dispositivo. Una **interrupción** es una señal que hace que la CPU deje lo que está haciendo, ejecute un fragmento corto de código, llamado manejador, y siga después donde estaba. Hay [once fuentes](https://psx-spx.consoledev.net/dev/ps1/system/interrupts/) de interrupciones, y la más importante es el **vertical blank**, o borrado vertical. La GPU la envía cada vez que termina de mostrar una imagen.

psyqo instala los manejadores y te ofrece algo más cómodo: un método `frame` al que llama una vez por imagen, y callbacks para lo demás. Se ejecutan en la misma CPU que todo lo demás, así que un callback lento retrasa tu juego como cualquier otra función lenta.

## El programa en marcha

El resto del programa prepara la pantalla y muestra los resultados. Este es el código de cada fotograma:

```cpp
--8<-- "examples/tour/tour.cpp:frame"
```

Este código toma tres precauciones:

- `fastEnterCriticalSection` desactiva las interrupciones, porque el tiempo de un manejador que se ejecutara en medio de una medición también se contaría.
- Cada medición se hace dos veces y se descarta el primer resultado. La primera vez, la CPU tiene que traer el propio código desde la RAM principal, y queremos medir solo las lecturas.
- Se queda con la medición más rápida de todas las que ha visto. De vez en cuando la RAM tiene que hacer una pausa para refrescar su contenido, y una medición que coincide con esa pausa sale más larga.

<figure class="book-screen" markdown="0">
<img src="../img/tour.png" width="720" height="540" alt="El programa en un televisor: una lista de siete nombres con su coste en ciclos, desde 1 para el scratchpad hasta 27 para la ROM de la BIOS.">
<figcaption>El programa en una consola real. Llegó por un cable serie, así que estos son los números más bajos.</figcaption>
</figure>

<p class="book-run">
<a class="md-button" target="_blank" href="https://tools.psx.dev/redux/?exe=https://learn.consoledev.net/play/tour.ps-exe">Ejecutar en el navegador</a>
</p>

Puedes [descargar el programa](/play/tour.ps-exe) o compilarlo con `make` a partir de [su código fuente](https://github.com/ps1dev/learn/tree/main/examples/tour). En PCSX-Redux, usa *Archivo, Cargar binario*. Allí los números saldrán mal: todas las líneas muestran dos o tres ciclos. El emulador le asigna a cada instrucción un coste medio aproximado, lea lo que lea. Si necesitas saber cuántos ciclos tarda algo, mídelo en una consola real.

## Pruébalo

1. Cierra esta página y dibuja de memoria el esquema de la consola. Coloca las tres memorias, marca el lado rápido y el lento, y después compruébalo.
2. Supón que añades a la lista del programa la dirección `0xbf801080`, un registro del controlador de DMA, con `Width::Word`. ¿Cuántos ciclos mostraría una consola real?
3. El scratchpad es siete veces más rápido que la RAM principal, pero solo tiene 1 KB. Piensa en algún bucle que hayas escrito y que lea una y otra vez la misma tabla pequeña. ¿Cabría la tabla?
4. Los juegos reproducen video desde el disco. Sigue el camino de una imagen desde el controlador del CD-ROM hasta el televisor. ¿Por qué partes pasa, y por qué buses?

??? question "Respuestas a las preguntas 2 y 4"

    **2.** Cinco, como el estado de las interrupciones. El controlador de DMA está dentro del chip de la CPU, y [todos los registros que hay allí responden en el mismo tiempo](https://psx-spx.consoledev.net/dev/ps1/cpu/cpuspecifications/#load-timing).

    **4.** La imagen pasa del controlador del CD-ROM a la RAM principal por el bus del sistema. Allí la CPU hace un primer paso de descompresión. Después viaja por el bus de la RAM al MDEC, que la descomprime, y vuelve por el mismo bus a la RAM principal. Por último llega por el bus de la GPU hasta la GPU, que la guarda en la VRAM y la muestra. Son cuatro transferencias de DMA, y la RAM principal está en un extremo de todas ellas.

El [capítulo siguiente](the-cpu.md) se ocupa de la CPU: en qué se convierte tu C++, y qué costumbres de las máquinas modernas te van a perjudicar aquí.
