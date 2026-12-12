// The workspace's panels (src/layout.rs): dragging a divider resizes the
// columns, or the panels in a column, and dragging a panel's header moves it
// beside another panel (by its grip, or its header's free space). Like tile-drag.js, the module owns the pointer while
// it drags, shows the drop zone in an overlay of its own, and reports only
// the result, which the app saves and renders:
//   {kind: "columns", sizes: [px, ...]}            every column's width
//   {kind: "slots", column: n, sizes: [px, ...]}   a column's panels' heights
//   {kind: "move", panel, target, zone}            zone: above|below|left|right
// While a divider moves, the module sets the flex of the elements beside it;
// the app's next render sets the same.
function installDock(report) {
  const MIN_COLUMN = 160, MIN_PANEL = 48, DRAG_START = 5;
  const overlay = document.createElement("div");
  overlay.className = "dock-drop";
  overlay.setAttribute("aria-hidden", "true");
  overlay.hidden = true;
  document.body.append(overlay);
  let active = null;

  // A divider sizes the elements on both sides of it; every sibling's size
  // is pinned at once, so the weights stay in one scale.
  function startResize(splitter, event) {
    const container = splitter.parentElement;
    const vertical = splitter.dataset.split === "columns";
    const items = [...container.children].filter((child) =>
      child.matches(vertical ? ".dock-column" : ".dock-panel"));
    const index = Number(splitter.dataset.index);
    const sizes = items.map((item) => {
      const rect = item.getBoundingClientRect();
      return vertical ? rect.width : rect.height;
    });
    const minimum = vertical ? MIN_COLUMN : MIN_PANEL;
    active = {
      kind: "resize", splitter, vertical, items, index, sizes, minimum,
      original: items.map((item) => item.style.flex),
      start: vertical ? event.clientX : event.clientY,
      column: vertical ? null : Number(splitter.dataset.column),
    };
    document.body.classList.add(vertical ? "dock-resizing-columns" : "dock-resizing-rows");
    apply(sizes);
  }
  function apply(sizes) {
    active.items.forEach((item, at) => {
      item.style.flex = `${sizes[at]} ${sizes[at]} 0px`;
    });
  }
  function moveResize(event) {
    const delta = (active.vertical ? event.clientX : event.clientY) - active.start;
    const sizes = active.sizes.slice();
    const before = active.index, after = active.index + 1;
    const total = sizes[before] + sizes[after];
    const first = Math.min(Math.max(sizes[before] + delta, active.minimum), total - active.minimum);
    sizes[before] = first;
    sizes[after] = total - first;
    active.current = sizes;
    apply(sizes);
  }
  function endResize() {
    if (active.current) {
      const sizes = active.current.map((size) => Math.round(size));
      report(active.vertical ? {kind: "columns", sizes} : {kind: "slots", column: active.column, sizes});
    }
  }

  // A panel's header carries it; the zone is the part of the panel under
  // the pointer: its outer fifths at the sides make a new column, else its
  // top or bottom half puts it above or below.
  function dropAt(x, y) {
    const element = document.elementFromPoint(x, y);
    const panel = element && element.closest(".dock-panel");
    if (!panel || panel === active.panel) return null;
    const rect = panel.getBoundingClientRect();
    const across = (x - rect.left) / rect.width, down = (y - rect.top) / rect.height;
    let zone, box;
    if (across < 0.2) {
      zone = "left";
      box = {left: rect.left, top: rect.top, width: rect.width / 2, height: rect.height};
    } else if (across > 0.8) {
      zone = "right";
      box = {left: rect.left + rect.width / 2, top: rect.top, width: rect.width / 2, height: rect.height};
    } else if (down < 0.5) {
      zone = "above";
      box = {left: rect.left, top: rect.top, width: rect.width, height: rect.height / 2};
    } else {
      zone = "below";
      box = {left: rect.left, top: rect.top + rect.height / 2, width: rect.width, height: rect.height / 2};
    }
    return {target: panel.dataset.panel, zone, box};
  }
  function moveDrag(event) {
    if (!active.dragging) {
      if (Math.hypot(event.clientX - active.x, event.clientY - active.y) < DRAG_START) return;
      active.dragging = true;
      active.panel.classList.add("dock-dragging");
      document.body.classList.add("dock-moving");
      const ghost = document.createElement("div");
      ghost.className = "dock-ghost";
      ghost.setAttribute("aria-hidden", "true");
      ghost.textContent = active.panel.getAttribute("aria-label") || "";
      document.body.append(ghost);
      active.ghost = ghost;
    }
    active.ghost.style.left = `${event.clientX + 12}px`;
    active.ghost.style.top = `${event.clientY + 12}px`;
    active.drop = dropAt(event.clientX, event.clientY);
    if (active.drop) {
      const box = active.drop.box;
      Object.assign(overlay.style, {
        left: `${box.left}px`, top: `${box.top}px`, width: `${box.width}px`, height: `${box.height}px`,
      });
      overlay.hidden = false;
    } else {
      overlay.hidden = true;
    }
  }
  function endDrag() {
    if (active.dragging && active.drop) {
      report({kind: "move", panel: active.panel.dataset.panel, target: active.drop.target, zone: active.drop.zone});
    }
  }

  function finish(event, commit) {
    if (!active) return;
    const previous = active;
    if (commit) {
      previous.kind === "resize" ? endResize() : endDrag();
    }
    // A divider let go of where it started, or cancelled, leaves the sizes
    // as the app last rendered them.
    if (previous.kind === "resize" && !(commit && previous.current)) {
      previous.items.forEach((item, at) => { item.style.flex = previous.original[at]; });
    }
    if (previous.capture && previous.capture.hasPointerCapture?.(event.pointerId)) {
      previous.capture.releasePointerCapture(event.pointerId);
    }
    previous.ghost?.remove();
    previous.panel?.classList.remove("dock-dragging");
    overlay.hidden = true;
    document.body.classList.remove("dock-resizing-columns", "dock-resizing-rows", "dock-moving");
    // A drag that was let go of over a button doesn't also click it.
    if (previous.dragging) {
      const swallow = (click) => { click.stopPropagation(); click.preventDefault(); };
      window.addEventListener("click", swallow, {capture: true, once: true});
      setTimeout(() => window.removeEventListener("click", swallow, {capture: true}), 0);
    }
    active = null;
  }

  document.addEventListener("pointerdown", (event) => {
    if (event.button !== 0 || active) return;
    const splitter = event.target.closest?.(".splitter");
    if (splitter) {
      event.preventDefault();
      startResize(splitter, event);
      splitter.setPointerCapture?.(event.pointerId);
      active.capture = splitter;
      return;
    }
    // A panel's grip carries it, and so does its header's free space; tabs
    // and other controls keep their clicks.
    const grip = event.target.closest?.(".grip");
    const header = event.target.closest?.(".panel-header");
    if (!grip && (!header || event.target.closest("button, input, select, a"))) return;
    const panel = (grip || header).closest(".dock-panel");
    if (!panel) return;
    active = {kind: "drag", panel, x: event.clientX, y: event.clientY, dragging: false};
  });
  document.addEventListener("pointermove", (event) => {
    if (!active) return;
    if (active.kind === "resize") moveResize(event);
    else moveDrag(event);
  });
  document.addEventListener("pointerup", (event) => finish(event, true));
  document.addEventListener("pointercancel", (event) => finish(event, false));
  document.addEventListener("keydown", (event) => {
    if (active && event.key === "Escape") {
      event.stopPropagation();
      finish(event, false);
    }
  }, true);
}
