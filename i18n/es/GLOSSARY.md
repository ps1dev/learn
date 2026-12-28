# Spanish glossary

For whoever translates a page or reviews one. The explanations are in English because the reference text is.

## Rules

- Code, identifiers, register names, file names and program output stay as they are. So do the comments in the examples: the pages include the very files that CI builds and readers download, and a translated copy would be a second program to keep in step. When a comment says something the text around it doesn't, the Spanish text says it.
- When a program prints an English word the reader needs, the text gives its meaning once: «status» (estado).
- Neutral Spanish. The reader is «tú», never «vos» or «vosotros». Words that belong to one country are avoided: neither «ordenador» nor «computadora», but «PC» or «máquina».
- The words come from the Spanish interface of PCSX-Redux (`i18n/es_ES.po` there), so that the book and the emulator agree. The exceptions are listed below.
- An English term that stays is explained in Spanish the first time a chapter uses it.
- Numbers: a decimal point, because the code and the screens have one, and a no-break space every three digits from five digits on: 2152.5, 566 000, 1024. Quotation marks are «these».
- Titles and headings have a capital only at the start.
- psx-spx section names in links stay in English, since the page behind them is.

## Stays in English

| Term | Use |
|---|---|
| psyqo, PCSX-Redux, psx-spx | names |
| CPU, GPU, SPU, RAM, VRAM, BIOS, ROM | feminine: la CPU, la BIOS, la ROM |
| GTE, MDEC, DMA, CD-ROM | masculine: el GTE, el DMA, el CD-ROM |
| CLUT | el CLUT; explained as «paleta» |
| scratchpad | el scratchpad |
| framebuffer | el framebuffer |
| callback | el callback |
| ordering table, OT | la ordering table. Spain says «tabla de ordenación» and Latin America «tabla de ordenamiento», and the class is called `OrderingTable` |
| vertical blank, VBlank | el vertical blank; «borrado vertical» the first time. The signal is «sincronización vertical» in Redux when it is called vsync |
| polling | el polling; «sondeo» the first time |
| Memory Card | la Memory Card, the name on the box in Spanish-speaking countries |
| sprite, shader, bit, byte, kernel, hardware, software, chip, bus | plural «buses», «chips» |

## Translated

| English | Spanish |
|---|---|
| address | dirección |
| boot | arrancar, el arranque |
| breakpoint | punto de interrupción |
| buffer | búfer |
| build (a program) | compilar |
| cache | la caché |
| clock cycle | ciclo |
| controller, pad | mando |
| core | núcleo |
| cost (in cycles) | coste, costar |
| critical section | sección crítica |
| debugger | depurador |
| device | dispositivo |
| display area | área de visualización |
| dithering | tramado |
| drawing area, drawing offset | área de dibujo, desplazamiento de dibujo |
| drive | lector |
| expansion port | puerto de expansión |
| fixed point, floating point | coma fija, coma flotante |
| frame | fotograma; the method is `frame` |
| interrupt | interrupción |
| load, read | lectura; «cargar» only for the CPU's load instructions |
| logger | registro de mensajes, since «registro» alone is a register |
| main RAM | RAM principal |
| memory map | mapa de memoria |
| palette | paleta |
| register | registro |
| sample (sound) | muestra |
| semi-transparency | semitransparencia |
| serial port, serial cable | puerto serie, cable serie |
| sound RAM | RAM de sonido |
| store, write | escritura |
| texture page, texture window | página de texturas, ventana de texturas |
| timer | temporizador |
| transfer | transferencia |
| triangle, vertex | triángulo, vértice |
| viewer | visualizador |
| voice | voz |

## Different from PCSX-Redux

| English | Redux | Book | Why |
|---|---|---|---|
| primitive | primitivo | la primitiva | the usual word in Spanish texts about graphics |
| handler | controlador | el manejador | the book has a «controlador de DMA» and a «controlador de interrupciones», which are chips |
| word | «word» | la palabra | a chapter says «palabras de 32 bits», where there is no doubt |
| video | vídeo | video | both are correct, and most Spanish speakers say «video» |

## For the native reader

These choices are the ones to look at first: «coste» (or «costo»), «mando» (or «control»), «puerto serie» (or «puerto serial»), «fotograma» (or «cuadro», or plain «frame»), «primitiva», «manejador», «coma fija» (or «punto fijo»), and «ordering table» left in English.
