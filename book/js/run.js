// Runs the examples inside the page. Every link in a <p class="book-run">
// opens the emulator in a new tab. Where the browser lets a page share memory
// between threads, a plain click puts the emulator below the links instead.
if (window.crossOriginIsolated && window.SharedArrayBuffer) {
  const words = {
    en: {
      title: "PCSX-Redux running the example",
      stop: "Stop",
      tab: "Open in a new tab",
      keys:
        "Pad 1: arrow keys, X = Cross, Z = Square, S = Triangle, D = Circle, " +
        "Q = L1, R = R1, Enter = Start, Backspace = Select",
    },
    es: {
      title: "PCSX-Redux ejecutando el ejemplo",
      stop: "Detener",
      tab: "Abrir en otra pestaña",
      keys:
        "Mando 1: flechas, X = equis, Z = cuadrado, S = triángulo, D = círculo, " +
        "Q = L1, R = R1, Intro = Start, Retroceso = Select",
    },
  };
  const say = words[document.documentElement.lang] ?? words.en;
  let stop = () => {};

  for (const box of document.querySelectorAll(".book-run")) {
    for (const link of box.querySelectorAll("a")) {
      link.addEventListener("click", (event) => {
        if (event.ctrlKey || event.metaKey || event.shiftKey) return;
        event.preventDefault();
        stop();

        const frame = document.createElement("iframe");
        frame.className = "book-run-frame";
        frame.title = say.title;
        frame.allow = "cross-origin-isolated; autoplay; gamepad; fullscreen";
        const query = new URL(link.href).search;
        frame.src = "/redux/" + query.replaceAll("https://learn.consoledev.net/", "/") + "&embed";
        frame.addEventListener("load", () => {
          const canvas = frame.contentDocument.getElementById("canvas");
          if (canvas) canvas.focus();
        });

        const bar = document.createElement("p");
        bar.className = "book-run-bar";
        const button = document.createElement("button");
        button.type = "button";
        button.textContent = say.stop;
        const tab = document.createElement("a");
        tab.href = link.href;
        tab.target = "_blank";
        tab.textContent = say.tab;
        bar.append(button, tab);
        if ("pad" in link.dataset) {
          const keys = document.createElement("span");
          keys.textContent = say.keys;
          bar.append(keys);
        }

        // One emulator at a time, because
        // only one can keep the settings and memory cards.
        stop = () => {
          frame.remove();
          bar.remove();
          stop = () => {};
        };
        button.addEventListener("click", () => {
          stop();
          link.focus();
        });
        tab.addEventListener("click", () => stop());
        box.after(frame, bar);
      });
    }
  }
}
