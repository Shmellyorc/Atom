const sdkSelector = document.querySelector("[data-sdk-selector]");

if (sdkSelector) {
  const platforms = {
    linux: {
      name: "Linux",
      extension: "tar.gz",
      note: "Requires glibc 2.38 or newer.",
    },
    macos: {
      name: "macOS",
      extension: "tar.gz",
      notes: {
        x86_64: "Requires macOS 15 or newer on Intel.",
        arm64: "Requires macOS 26 or newer on Apple Silicon.",
      },
    },
    windows: {
      name: "Windows",
      extension: "zip",
      notes: {
        x86_64: "For 64-bit Intel and AMD PCs.",
        arm64: "For Windows on ARM.",
      },
    },
  };
  const title = document.getElementById("sdk-title");
  const note = document.getElementById("platform-note");
  const download = document.getElementById("sdk-download");
  const prompt = document.getElementById("shell-prompt");
  const checkCommand = document.getElementById("version-command");
  const release = sdkSelector.dataset.release;

  sdkSelector.querySelectorAll("fieldset").forEach((fieldset) => {
    fieldset.disabled = false;
  });

  function updateDownload() {
    const selection = new FormData(sdkSelector);
    const os = selection.get("platform");
    const arch = selection.get("arch");
    const platform = platforms[os];
    const isArm = arch === "arm64";
    const isWindows = os === "windows";
    const archive = "Atom-" + release + "-" + os + "-" + arch + "." + platform.extension;

    title.textContent = platform.name + " SDK";
    note.textContent = platform.note ?? platform.notes[arch];
    download.href = "https://github.com/Shmellyorc/Atom/releases/download/" + release + "/" + archive;
    download.setAttribute("aria-label", "Download " + platform.name + " " + (isArm ? "ARM64" : "x86-64") + " SDK");
    prompt.textContent = isWindows ? "PS> " : "$ ";
    checkCommand.textContent = isWindows ? "atom.exe --version" : "atom --version";
  }

  sdkSelector.addEventListener("change", updateDownload);
  window.addEventListener("pageshow", updateDownload);
  updateDownload();
}

const lessonNav = document.querySelector("[data-lesson-nav]");

if (lessonNav) {
  const chapters = Array.from(lessonNav.querySelectorAll("a"), (link) => ({
    link,
    section: document.getElementById(link.hash.slice(1)),
  }));
  let activeLink = chapters[0].link;

  function updateChapter() {
    const readingLine = Math.min(window.innerHeight * 0.25, 180);
    let chapter = chapters[0];

    for (const item of chapters) {
      if (item.section.getBoundingClientRect().top > readingLine) break;
      chapter = item;
    }

    const scrollEnd = document.documentElement.scrollHeight - window.innerHeight;
    if (scrollEnd > 0 && window.scrollY >= scrollEnd - 1) chapter = chapters.at(-1);

    if (chapter.link !== activeLink) {
      activeLink.removeAttribute("aria-current");
      chapter.link.setAttribute("aria-current", "location");
      activeLink = chapter.link;
    }
  }

  window.addEventListener("scroll", updateChapter, { passive: true });
  window.addEventListener("hashchange", updateChapter);
  window.addEventListener("pageshow", updateChapter);
  updateChapter();
}
