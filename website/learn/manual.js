const libraryJumpTargets = document.getElementById("library-jump-targets");
const movedLibraryLinks = new Map(libraryJumpTargets ? Object.entries(JSON.parse(libraryJumpTargets.textContent)) : []);

function followManualLink() {
  const id = location.hash.slice(1);
  const destination = movedLibraryLinks.get(id);
  if (destination) {
    location.replace(destination);
    return;
  }
  const entry = document.getElementById(id);
  if (entry?.matches("details.core-entry")) {
    entry.open = true;
    entry.scrollIntoView({ block: "start" });
  }
}

document.querySelector(".manual-guide").addEventListener("click", (event) => {
  const link = event.target.closest('a[href^="#"]');
  if (link && link.hash === location.hash) followManualLink();
});
window.addEventListener("hashchange", followManualLink);
followManualLink();
