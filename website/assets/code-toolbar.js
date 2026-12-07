if (navigator.clipboard) {
  const status = document.createElement("span");
  status.className = "sr-only";
  status.setAttribute("role", "status");
  document.body.append(status);

  for (const button of document.querySelectorAll("[data-copy-code]")) {
    const code = button.closest("figure").querySelector("pre > code");
    let reset;
    button.hidden = false;
    button.addEventListener("click", async () => {
      clearTimeout(reset);
      status.textContent = "";
      try {
        const prompt = code.querySelector(".prompt");
        const source = prompt ? code.textContent.slice(prompt.textContent.length) : code.textContent;
        await navigator.clipboard.writeText(source);
        button.textContent = "Copied";
        status.textContent = "Code copied.";
      } catch {
        const range = document.createRange();
        range.selectNodeContents(code);
        const selection = window.getSelection();
        selection.removeAllRanges();
        selection.addRange(range);
        status.textContent = "Copy failed. The code is selected for manual copying.";
      }
      reset = setTimeout(() => { button.textContent = "Copy code"; }, 1800);
    });
  }
}
