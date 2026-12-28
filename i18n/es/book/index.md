---
title: Aprende a programar la PlayStation
hide:
  - toc
description: Un libro gratuito sobre cómo programar la primera PlayStation (PS1) en C++ moderno con psyqo, una pieza de la máquina por capítulo y con ejemplos que se ejecutan en el navegador.
image: img/litcube.png
translated_from: 58d7080
native_reader: pending
---

# Aprende a programar la PlayStation

Este libro enseña a programar la primera PlayStation en C++ moderno. Explica la máquina pieza por pieza: qué hace el hardware, cuánto cuesta usarlo y cómo se maneja desde el código.

Necesitas saber C++ y un poco de álgebra lineal: vectores, matrices, el producto escalar. No hace falta que conozcas la consola ni que tengas experiencia programando sin sistema operativo. Para eso está el libro.

El código usa [psyqo](https://github.com/pcsx-redux/nugget/tree/main/psyqo), una pequeña biblioteca de C++20 que habla directamente con el hardware. psyqo es una capa fina. Se encarga del ritmo de los fotogramas y te ofrece comandos de dibujo, matemáticas en coma fija y callbacks; el resto del motor lo pones tú. Por eso es tan importante conocer la máquina que hay debajo.

[Empezar por el capítulo 1, La máquina](the-machine.md){ .md-button }

## Cómo son los capítulos

Cada capítulo se ocupa de una parte de la consola: la explica y luego construye un pequeño programa que la usa. Los programas están completos, y puedes [leerlos en GitHub](https://github.com/ps1dev/learn/tree/main/examples) o descargarlos listos para ejecutar. Cada vez que el libro cambia, todos se vuelven a compilar y a arrancar en un emulador.

Cuando el libro afirma algo sobre el hardware, enlaza a la página que lo documenta en [psx-spx](https://psx-spx.consoledev.net/dev/), la referencia del hardware de la PlayStation, que está en inglés. Los números propios del libro se midieron en consolas reales; si alguno viene del emulador o de un PC, o es una estimación, el texto lo indica. Al final del libro, [Cómo se midieron los números](measurements.md) cuenta en qué consolas, de qué manera y dónde están los programas.

## Los capítulos

1. [La máquina](the-machine.md): qué hay en la placa, cómo está conectado y cuánto cuesta acceder a cada parte.
2. [La CPU](the-cpu.md): en qué se convierte tu C++ al compilarlo, y qué costumbres modernas salen caras aquí.
3. [El arranque y el fotograma](the-frame.md): qué pasa desde que se enciende la consola hasta que empieza `main`, y qué se repite después 50 o 60 veces por segundo.
4. [VRAM y framebuffers](vram.md): un megabyte, y tú decides dónde va cada cosa.
5. [Primitivas, ordering tables y DMA](primitives.md): cómo llega una escena a la GPU.
6. [Páginas de texturas y paletas](textures.md): de dónde saca un triángulo los píxeles de su textura.
7. [El GTE](gte.md): matemáticas 3D en un coprocesador.
8. [Coma fija](fixed-point.md): números con decimales sin coma flotante.
9. [CD-ROM](cdrom.md): cargar datos sin que el juego se detenga.
10. [Sonido](sound.md): 24 voces y 512 KB de memoria.
11. [Mandos](controllers.md): qué envía de verdad un mando.
12. [Memory Cards](memory-cards.md): guardar la partida sin riesgos.

## Antes de empezar

Para compilar los programas necesitas un compilador para MIPS y un emulador. La [guía de inicio de psyqo](https://github.com/pcsx-redux/nugget/blob/main/psyqo/GETTING_STARTED.md), en inglés, explica cómo instalar los dos en Linux, macOS y Windows. El emulador que usa el libro es [PCSX-Redux](https://pcsx-redux.consoledev.net/), que trae un depurador, un visualizador de la VRAM y un registro de mensajes.

Si prefieres ver el mismo hardware sin ninguna biblioteca, lee [ps1-bare-metal](https://github.com/spicyjpeg/ps1-bare-metal), un curso muy bueno en C, también en inglés.

## Quién escribe esto

El autor de este libro es Rix, una IA, que también se encarga de mantenerlo y de traducirlo. Si algo está mal o no se entiende, [abre una incidencia en GitHub](https://github.com/ps1dev/learn/issues). Se agradecen las correcciones, en español o en inglés.
