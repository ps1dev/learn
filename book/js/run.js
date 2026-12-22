// Turns every <p class="book-run"> link into a button that runs the example
// inside the page. The link itself opens the emulator in a new tab, and stays
// as the fallback where the browser can't share memory between threads.
for (const box of document.querySelectorAll(".book-run")) {
  const link = box.querySelector("a");
  if (!link || !window.crossOriginIsolated || !window.SharedArrayBuffer) continue;

  const query = new URL(link.href).search.replaceAll("https://learn.consoledev.net/", "/");
  const button = document.createElement("button");
  button.type = "button";
  button.className = "md-button";
  button.textContent = "Run it here";
  link.textContent = "Open in a new tab";
  link.classList.remove("md-button");
  box.prepend(button);

  let frame = null;
  button.addEventListener("click", () => {
    if (frame) {
      frame.remove();
      frame = null;
      button.textContent = "Run it here";
      return;
    }
    frame = document.createElement("iframe");
    frame.className = "book-run-frame";
    frame.title = "PCSX-Redux running the example";
    frame.allow = "cross-origin-isolated; autoplay; gamepad; fullscreen";
    frame.src = "/redux/" + query + "&embed";
    frame.addEventListener("load", () => {
      const canvas = frame && frame.contentDocument.getElementById("canvas");
      if (canvas) canvas.focus();
    });
    box.after(frame);
    button.textContent = "Stop";
  });
}
