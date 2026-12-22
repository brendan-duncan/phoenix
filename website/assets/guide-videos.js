// Local MP4s work on the published site and in a guide opened from disk.
(() => {
  const catalog = GUIDE_VIDEOS;
  const pages = new Map(NAV.flatMap(group => group.pages.map(p => [p.href, p.title])));
  const library = document.getElementById("video-library");

  function player(host, ids, initial) {
    const box = document.createElement("div");
    box.className = "demo-player";
    box.innerHTML = [
      '<select aria-label="Choose a demonstration"></select>',
      '<video controls muted playsinline preload="none" width="800" height="450"></video>',
      '<div class="demo-links"><a></a></div>',
      '<ol></ol>'
    ].join("");
    const select = box.querySelector("select");
    const movie = box.querySelector("video");
    const link = box.querySelector("a");
    const steps = box.querySelector("ol");
    host.append(box);

    function show(id) {
      movie.pause();
      const demo = catalog[id];
      const path = "assets/videos/" + id;
      select.value = id;
      movie.poster = path + ".webp";
      movie.src = path + ".mp4";
      movie.setAttribute("aria-label", demo.title);
      link.href = (library ? demo.page : "videos") + ".html#demo-" + id;
      link.textContent = library ? "Read the guide" : "Video library";
      steps.replaceChildren(...demo.steps.map(text => {
        const li = document.createElement("li");
        li.textContent = text;
        return li;
      }));
    }

    function update(choices, preferred) {
      box.hidden = !choices.length;
      movie.pause();
      select.replaceChildren();
      let group;
      for (const id of choices) {
        const demo = catalog[id];
        const label = pages.get(demo.page + ".html");
        if (!group || group.label !== label) {
          group = document.createElement("optgroup");
          group.label = label;
          select.append(group);
        }
        group.append(new Option(demo.title, id));
      }
      if (choices.length) show(choices.includes(preferred) ? preferred : choices[0]);
    }

    function remember() {
      history.replaceState(null, "", "#demo-" + select.value);
    }
    select.addEventListener("change", () => {
      show(select.value);
      remember();
    });
    movie.addEventListener("play", () => {
      remember();
      document.querySelectorAll(".demo-player video").forEach(v => {
        if (v !== movie) v.pause();
      });
    });
    if (library) {
      const filter = library.querySelector("input");
      const count = library.querySelector('[role="status"]');
      function search(preferred) {
        const normalize = s => s.toLowerCase().normalize("NFD").replace(/\p{M}/gu, "");
        const query = normalize(filter.value.trim());
        const words = query.split(/\s+/);
        const matches = ids.filter(id => {
          const demo = catalog[id];
          const text = normalize([demo.title, pages.get(demo.page + ".html"), ...demo.steps].join(" "));
          return words.every(word => text.includes(word));
        });
        count.textContent = matches.length ? matches.length + (matches.length === 1 ? " video" : " videos")
          : "No matches. Try a tool name or a shorter phrase.";
        const titleMatch = matches.find(id => normalize(catalog[id].title).includes(query));
        update(matches, query && titleMatch ? titleMatch : preferred);
      }
      filter.addEventListener("input", () => {
        search(select.value);
        if (!box.hidden) remember();
      });
      search(initial);
    } else {
      select.hidden = ids.length === 1;
      update(ids, initial);
      host.addEventListener("toggle", () => { if (!host.open) movie.pause(); });
    }
    return show;
  }

  const requested = () => location.hash.replace(/^#demo-/, "");
  if (library) {
    const ids = Object.keys(catalog).sort((a, b) =>
      catalog[a].page.localeCompare(catalog[b].page) || catalog[a].title.localeCompare(catalog[b].title));
    player(library, ids, ids.includes(requested()) ? requested() : "soft-selection");
    return;
  }

  // Keep long tool reference pages compact. No player or poster until expanded.
  for (const host of document.querySelectorAll("[data-demos]")) {
    const ids = host.dataset.demos.split(/\s+/);
    const details = document.createElement("details");
    const summary = document.createElement("summary");
    summary.textContent = ids.length === 1 ? "Watch " + catalog[ids[0]].title
      : "Watch " + ids.length + " demonstrations";
    details.append(summary);
    host.append(details);
    let show;
    function openRequested() {
      const id = requested();
      if (!ids.includes(id)) return;
      details.open = true;
      if (show) show(id);
      else show = player(details, ids, id);
      details.scrollIntoView();
    }
    details.addEventListener("toggle", () => {
      if (details.open && !show) show = player(details, ids, ids[0]);
    });
    openRequested();
    window.addEventListener("hashchange", openRequested);
  }
})();
