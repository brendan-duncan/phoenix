// Load animated artwork only on request. Stopping restores the chosen still.
(() => {
  const gallery = document.querySelector(".learning-grid");
  if (!gallery) return;
  let active;
  function stop() {
    if (!active) return;
    active.image.src = active.still;
    active.button.setAttribute("aria-pressed", "false");
    active.button.title = "Play preview";
    active = null;
  }

  for (const image of gallery.querySelectorAll("img[data-movie]")) {
    const button = document.createElement("button");
    button.type = "button";
    button.title = "Play preview";
    button.setAttribute("aria-label", "Preview " + image.closest(".learning-card").querySelector("strong").textContent);
    button.setAttribute("aria-pressed", "false");
    button.addEventListener("click", () => {
      const playing = active?.image === image;
      stop();
      if (playing) return;
      active = { button, image, still: image.src };
      image.src = image.dataset.movie;
      button.title = "Stop preview";
      button.setAttribute("aria-pressed", "true");
    });
    image.after(button);
  }
  document.addEventListener("visibilitychange", () => { if (document.hidden) stop(); });
  const filters = document.querySelector(".learning-filters");
  if (!filters) return;
  const search = filters.querySelector("input");
  const topic = filters.querySelector("select");
  const cards = Array.from(gallery.children);
  const tags = cards.map(card => card.dataset.topics.split("|"));
  for (const tag of new Set(tags.flat())) topic.add(new Option(tag, tag));

  function filter() {
    const query = search.value.trim().toLowerCase();
    let count = 0;
    cards.forEach((card, i) => {
      const text = card.textContent + " " + tags[i].join(" ");
      card.hidden = (topic.value && !tags[i].includes(topic.value)) || !text.toLowerCase().includes(query);
      if (!card.hidden) count++;
      else if (active && card.contains(active.image)) stop();
    });
    filters.querySelector("output").textContent = count === 1 ? "1 lesson" : count + " lessons";
    document.querySelector(".learning-empty").hidden = count > 0;
  }
  filters.hidden = false;
  search.addEventListener("input", filter);
  topic.addEventListener("change", filter);
  filter();
})();
