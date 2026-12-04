const sidebar = document.querySelector(".doc-sidebar");
const drawer = document.querySelector(".doc-drawer-toggle");
const tree = document.querySelector("[data-doc-tree]");

function toggleDrawer(open) {
  drawer.setAttribute("aria-expanded", String(open));
  sidebar.classList.toggle("is-open", open);
}

if (drawer && sidebar) {
  drawer.addEventListener("click", () => toggleDrawer(drawer.getAttribute("aria-expanded") !== "true"));
  document.addEventListener("keydown", (event) => {
    if (event.key === "Escape" && drawer.getAttribute("aria-expanded") === "true") {
      toggleDrawer(false);
      drawer.focus();
    }
  });
  sidebar.addEventListener("click", (event) => {
    if (event.target.closest("a")) toggleDrawer(false);
  });
}

if (tree) {
  const key = "atom-doc-nav:" + tree.dataset.docTree;
  const branches = Array.from(tree.querySelectorAll("details"));
  let remembered = [];
  try {
    remembered = JSON.parse(sessionStorage.getItem(key)) || [];
  } catch {
    // The tree works without stored state.
  }
  for (const branch of branches) {
    branch.open ||= remembered.includes(branch.dataset.navGroup);
    branch.addEventListener("toggle", () => {
      try {
        sessionStorage.setItem(key, JSON.stringify(
          branches.filter((item) => item.open).map((item) => item.dataset.navGroup)
        ));
      } catch {
        // Opening a category does not depend on storage.
      }
    });
  }
}

function markCurrentTopic() {
  if (!tree) return;
  const links = Array.from(tree.querySelectorAll("a"));
  for (const link of links) {
    if (link.getAttribute("aria-current") === "location") link.removeAttribute("aria-current");
  }
  const current = links.find((link) => location.hash && link.href === location.href);
  if (current) {
    current.setAttribute("aria-current", "location");
    const branch = current.closest("details");
    if (branch) branch.open = true;
  }
  const selected = current || tree.querySelector('[aria-current="page"]');
  if (!selected || !tree.clientHeight) return;
  const panel = tree.getBoundingClientRect();
  const item = selected.getBoundingClientRect();
  if (item.top < panel.top || item.bottom > panel.bottom) {
    tree.scrollTop += item.top - panel.top - tree.clientHeight / 3;
  }
}

window.addEventListener("hashchange", markCurrentTopic);
markCurrentTopic();

if (navigator.clipboard) {
  const reset = new WeakMap();
  for (const button of document.querySelectorAll("[data-copy-code]")) {
    if (button.closest("figure").querySelector("figcaption > span")?.textContent === "Output") continue;
    button.hidden = false;
    const code = button.closest("figure").querySelector("code");
    button.addEventListener("click", async () => {
      clearTimeout(reset.get(button));
      try {
        await navigator.clipboard.writeText(code.textContent);
        button.textContent = "Copied";
      } catch {
        button.textContent = "Select the code to copy";
      }
      reset.set(button, setTimeout(() => { button.textContent = "Copy code"; }, 1800));
    });
  }
}

const legacy = document.getElementById("doc-legacy-links");
if (legacy && location.hash) {
  const target = JSON.parse(legacy.textContent)[location.hash.slice(1)];
  if (typeof target === "string") location.replace(target);
}

const resultsList = document.getElementById("search-results");
const searchStatus = document.getElementById("search-status");
const searchInput = document.getElementById("search-query");

function normalize(text) {
  return text.toLowerCase().trim().replace(/\(\)$/, "");
}

function rank(item, query) {
  const title = normalize(item.title);
  const group = normalize(item.group);
  const description = normalize(item.description);
  if (title === query || item.aliases?.includes(query)) return 100;
  if (title.split(".").at(-1) === query) return 85;
  if (title.startsWith(query)) return 75;
  if (title.includes(query)) return 65;
  if (group === query) return 45;
  if (description.includes(query)) return 32;
  return query.split(/\s+/).every((word) => (title + " " + group + " " + description).includes(word)) ? 20 : 0;
}

async function showSearch() {
  const query = new URLSearchParams(location.search).get("q") || "";
  searchInput.value = query;
  if (!query.trim()) return;
  searchStatus.textContent = "Searching…";

  try {
    const url = new URL(resultsList.closest("main").dataset.docIndex, location.href);
    const response = await fetch(url);
    if (!response.ok) throw new Error("Search index unavailable");
    const index = await response.json();
    const results = index.results.map((item) => ({ item, score: rank(item, normalize(query)) }))
      .filter(({ score }) => score > 0)
      .sort((a, b) => b.score - a.score)
      .slice(0, 25);

    searchStatus.textContent = results.length
      ? results.length + (results.length === 1 ? " result" : " results shown")
      : "No results. Try a function name or a language topic.";
    for (const { item } of results) {
      const row = document.createElement("li");
      const link = document.createElement("a");
      link.href = new URL("../" + item.url, url);
      link.textContent = item.title;
      const category = document.createElement("small");
      category.textContent = item.group;
      const excerpt = document.createElement("p");
      excerpt.textContent = item.description;
      row.append(link, category, excerpt);
      resultsList.append(row);
    }
  } catch {
    searchStatus.textContent = "Search could not load. You can still browse the sidebar.";
  }
}
if (resultsList) showSearch();
