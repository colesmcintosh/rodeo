"use strict";

const status = document.getElementById("copy-status");

document.querySelectorAll("button[data-copy]").forEach((button) => {
  const source = document.getElementById(button.dataset.copy);
  if (!source || !navigator.clipboard?.writeText) return;
  button.hidden = false;
  let reset;
  button.addEventListener("click", async () => {
    clearTimeout(reset);
    try {
      await navigator.clipboard.writeText(source.textContent);
      button.textContent = "Copied!";
      status.textContent = "Copied to clipboard.";
    } catch {
      button.textContent = "Copy failed";
      status.textContent = "Automatic copy unavailable. Select and copy the text manually.";
    }
    reset = setTimeout(() => { button.textContent = "Copy"; }, 2000);
  });
});
