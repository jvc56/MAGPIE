// The workspace's panels (src/layout.rs): dragging a divider resizes the
// columns, or the panels in a column, and dragging a panel's header moves it
// beside another panel (by its grip, or its header's free space). A tab
// (History, Engine) is dragged by its name: beside a panel it
// becomes a box of its own, and on a box's tabs it joins them; a box of
// tabs dragged by its grip onto another's tabs joins them too. Like tile-drag.js, the module owns the pointer while
// it drags, shows the drop zone in an overlay of its own, and reports only
// the result, which the app saves and renders:
//   {kind: "columns", sizes: [px, ...]}            every column's width
//   {kind: "slots", column: n, sizes: [px, ...]}   a column's panels' heights
//   {kind: "move", panel, target, zone, tab, index} zone: above|below|left|right|tabs;
//                                                  tab: just that tab; index: among the tabs
//   {kind: "unseen", side}                         side: top|bottom|left|right
//   {kind: "unseenSize", across, size}             the strip's height (across) or width, px; 0 to fit
//   {kind: "fit", sizes: [px, ...]}                every column's width, fitted to the window
// While a divider moves, the module sets the flex of the elements beside it;
// the app's next render sets the same.
function installDock(report) {
  const MIN_COLUMN = 160, MIN_PANEL = 48, DRAG_START = 5;
  // The unseen tiles' strip is at least this big, and leaves the board at
  // least BOARD_ROOM.
  const MIN_STRIP = 32, BOARD_ROOM = 120;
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

  // Over a box's tabs, a tab (or a box of tabs) goes among them, before the
  // first tab whose middle is right of the pointer.
  function tabsDrop(element, x) {
    const strip = element.closest(".panel-tabs .tabs");
    if (!strip) return null;
    const panel = strip.closest(".dock-panel");
    const tabbed = active.kind === "tab" || active.panel.matches(".panel-tabs");
    if (!panel || !tabbed || (active.kind !== "tab" && panel === active.panel)) return null;
    const tabs = [...strip.querySelectorAll(".tab[data-tab]")];
    let index = tabs.findIndex((tab) => {
      const rect = tab.getBoundingClientRect();
      return x < rect.left + rect.width / 2;
    });
    if (index < 0) index = tabs.length;
    const rect = strip.getBoundingClientRect();
    const edge = index < tabs.length
      ? tabs[index].getBoundingClientRect().left
      : tabs[tabs.length - 1].getBoundingClientRect().right;
    const box = {left: Math.max(rect.left, edge - 3), top: rect.top, width: 6, height: rect.height};
    return {target: panel.dataset.panel, zone: "tabs", index, box};
  }
  // A panel's header carries it; the zone is the part of the panel under
  // the pointer: its outer fifths at the sides make a new column, else its
  // top or bottom half puts it above or below. A tab can split off beside
  // its own box, if the box has another tab.
  function dropAt(x, y) {
    const element = document.elementFromPoint(x, y);
    if (!element) return null;
    const among = tabsDrop(element, x);
    if (among) return among;
    const panel = element.closest(".dock-panel");
    if (!panel) return null;
    if (panel === active.panel) {
      const others = active.kind === "tab" && panel.querySelectorAll(".tab[data-tab]").length > 1;
      if (!others) return null;
    }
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
    return {target: panel.dataset.panel, zone, index: 0, box};
  }
  function moveDrag(event) {
    if (!active.dragging) {
      if (Math.hypot(event.clientX - active.x, event.clientY - active.y) < DRAG_START) return;
      active.dragging = true;
      active.dim.classList.add("dock-dragging");
      document.body.classList.add("dock-moving");
      const ghost = document.createElement("div");
      ghost.className = "dock-ghost";
      ghost.setAttribute("aria-hidden", "true");
      ghost.textContent = active.label;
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
      const tab = active.kind === "tab";
      report({
        kind: "move", panel: tab ? active.tab : active.panel.dataset.panel,
        target: active.drop.target, zone: active.drop.zone, tab, index: active.drop.index,
      });
      closeFlyouts();
    }
  }

  // The unseen tiles' strip (src/components/side.rs) goes to the side of
  // the board nearest the pointer, measured against the board and strip
  // together, wherever the pointer is.
  function stripSide(x, y) {
    const rect = active.area.getBoundingClientRect();
    const across = (x - rect.left) / rect.width, down = (y - rect.top) / rect.height;
    const distances = {left: across, right: 1 - across, top: down, bottom: 1 - down};
    const side = Object.keys(distances).reduce((best, name) =>
      distances[name] < distances[best] ? name : best, "top");
    const band = 0.22;
    const box = {
      top: {left: rect.left, top: rect.top, width: rect.width, height: rect.height * band},
      bottom: {left: rect.left, top: rect.bottom - rect.height * band, width: rect.width, height: rect.height * band},
      left: {left: rect.left, top: rect.top, width: rect.width * band, height: rect.height},
      right: {left: rect.right - rect.width * band, top: rect.top, width: rect.width * band, height: rect.height},
    }[side];
    return {side, box};
  }
  function moveStrip(event) {
    if (!active.dragging) {
      if (Math.hypot(event.clientX - active.x, event.clientY - active.y) < DRAG_START) return;
      active.dragging = true;
      active.dim.classList.add("dock-dragging");
      document.body.classList.add("dock-moving");
    }
    active.drop = stripSide(event.clientX, event.clientY);
    const box = active.drop.box;
    Object.assign(overlay.style, {
      left: `${box.left}px`, top: `${box.top}px`, width: `${box.width}px`, height: `${box.height}px`,
    });
    overlay.hidden = false;
  }
  function endStrip() {
    if (active.dragging && active.drop && active.drop.side !== active.area.dataset.side) {
      report({kind: "unseen", side: active.drop.side});
    }
  }

  // The divider between the unseen tiles' strip and the board sizes the
  // strip: its height above or below the board, its width beside it.
  function startStripSize(splitter, event) {
    const area = splitter.closest(".board-unseen");
    const strip = area && area.querySelector(".unseen-strip");
    if (!strip) return false;
    const side = area.dataset.side;
    const across = side === "top" || side === "bottom";
    const rect = strip.getBoundingClientRect();
    active = {
      kind: "stripSize", splitter, area, strip, side, across,
      original: strip.style.cssText,
      start: across ? event.clientY : event.clientX,
      size: across ? rect.height : rect.width,
    };
    document.body.classList.add(across ? "dock-resizing-rows" : "dock-resizing-columns");
    return true;
  }
  function moveStripSize(event) {
    const delta = (active.across ? event.clientY : event.clientX) - active.start;
    const grows = active.side === "top" || active.side === "left" ? 1 : -1;
    const room = active.area.getBoundingClientRect();
    const most = Math.max(MIN_STRIP, (active.across ? room.height : room.width) - BOARD_ROOM);
    const size = Math.min(Math.max(active.size + grows * delta, MIN_STRIP), most);
    active.current = size;
    active.strip.style.flex = `0 0 ${size}px`;
    active.strip.style[active.across ? "maxHeight" : "maxWidth"] = "none";
  }
  function endStripSize() {
    if (active.current !== undefined) {
      report({kind: "unseenSize", across: active.across, size: Math.round(active.current)});
    }
  }

  function finish(event, commit) {
    if (!active) return;
    const previous = active;
    if (commit) {
      if (previous.kind === "resize") endResize();
      else if (previous.kind === "stripSize") endStripSize();
      else if (previous.kind === "strip") endStrip();
      else endDrag();
    }
    if (previous.kind === "stripSize" && !(commit && previous.current !== undefined)) {
      previous.strip.style.cssText = previous.original;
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
    previous.dim?.classList.remove("dock-dragging");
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
    const stripSplitter = event.target.closest?.(".unseen-splitter");
    if (stripSplitter) {
      event.preventDefault();
      if (startStripSize(stripSplitter, event)) {
        stripSplitter.setPointerCapture?.(event.pointerId);
        active.capture = stripSplitter;
      }
      return;
    }
    const stripGrip = event.target.closest?.(".unseen-grip");
    if (stripGrip) {
      const area = stripGrip.closest(".board-unseen");
      if (!area) return;
      event.preventDefault();
      const strip = stripGrip.closest(".unseen-strip");
      active = {kind: "strip", panel: strip, dim: strip, area, x: event.clientX, y: event.clientY, dragging: false};
      return;
    }
    // A tab's name carries the tab; a click without a drag still picks it.
    const tab = event.target.closest?.(".dock-panel .panel-header .tab[data-tab]");
    if (tab && !window.matchMedia("(max-width: 760px)").matches) {
      active = {
        kind: "tab", tab: tab.dataset.tab, panel: tab.closest(".dock-panel"), dim: tab,
        label: tab.textContent, x: event.clientX, y: event.clientY, dragging: false,
      };
      return;
    }
    // A panel's grip carries it, and so does its header's free space; tabs
    // and other controls keep their clicks.
    const grip = event.target.closest?.(".grip");
    const header = event.target.closest?.(".panel-header");
    if (!grip && (!header || event.target.closest("button, input, select, a"))) return;
    const panel = (grip || header).closest(".dock-panel");
    if (!panel) return;
    active = {
      kind: "drag", panel, dim: panel, label: panel.getAttribute("aria-label") || "",
      x: event.clientX, y: event.clientY, dragging: false,
    };
  });
  document.addEventListener("pointermove", (event) => {
    if (!active) return;
    if (active.kind === "resize") moveResize(event);
    else if (active.kind === "stripSize") moveStripSize(event);
    else if (active.kind === "strip") moveStrip(event);
    else moveDrag(event);
  });
  document.addEventListener("pointerup", (event) => finish(event, true));
  document.addEventListener("pointercancel", (event) => finish(event, false));
  // While the layout follows the window (.dock[data-fit], src/layout.rs),
  // the board's column is as wide as the board is tall, so the board is as
  // big as the window's height lets it be: the board's area wider than tall
  // gives the difference to the other columns, and narrower takes it from
  // them, down to MIN_OTHER_COLUMN each. A fit changes what wraps (the
  // unseen tiles, the rack), so it runs again until nothing moves, at most
  // MAX_FITS times a resize.
  const MIN_OTHER_COLUMN = 380, FIT_SLACK = 2, MAX_FITS = 8, FIT_DELAY_MS = 60;
  let fits = 0, fitTimer = 0, observedDock = null, observedArea = null;
  const observer = typeof ResizeObserver === "function"
    ? new ResizeObserver(() => scheduleFit()) : null;
  function scheduleFit() {
    clearTimeout(fitTimer);
    fitTimer = setTimeout(() => {
      fold();
      fit();
      centerRack();
    }, FIT_DELAY_MS);
  }
  function watch(dock, area) {
    if (!observer) return;
    if (dock !== observedDock) {
      if (observedDock) observer.unobserve(observedDock);
      observer.observe(dock);
      observedDock = dock;
    }
    if (area !== observedArea) {
      if (observedArea) observer.unobserve(observedArea);
      if (area) observer.observe(area);
      observedArea = area;
    }
  }
  function fit() {
    const dock = document.querySelector(".dock");
    if (!dock) return;
    const panel = dock.querySelector('.dock-panel[data-panel="board"]');
    const area = panel && panel.querySelector(".board-area");
    watch(dock, area);
    if (active || !area || dock.dataset.fit !== "true" || fits >= MAX_FITS) return;
    if (window.matchMedia("(max-width: 760px)").matches) return;
    // A folded column keeps its share for when it unfolds.
    const all = [...dock.children].filter((child) => child.matches(".dock-column"));
    const columns = all.filter((each) => !each.hasAttribute("data-folded"));
    const column = panel.closest(".dock-column");
    const index = columns.indexOf(column);
    if (index < 0 || columns.length < 2) return;
    const excess = area.clientWidth - area.clientHeight;
    // Settled: the next change gets its own fits.
    if (Math.abs(excess) <= FIT_SLACK) {
      fits = 0;
      return;
    }
    const widths = columns.map((each) => each.getBoundingClientRect().width);
    const room = widths.reduce((sum, width) => sum + width, 0);
    const others = room - widths[index];
    const most = room - (columns.length - 1) * MIN_OTHER_COLUMN;
    const target = Math.max(MIN_COLUMN, Math.min(widths[index] - excess, most));
    if (Math.abs(target - widths[index]) <= FIT_SLACK || others <= 0) {
      fits = 0;
      return;
    }
    const scale = (room - target) / others;
    const fitted = widths.map((width, at) => Math.round(at === index ? target : width * scale));
    const sizes = all.map((each) => {
      const at = columns.indexOf(each);
      return at < 0 ? (parseFloat(each.style.flexGrow) || MIN_COLUMN) : fitted[at];
    });
    fits += 1;
    report({kind: "fit", sizes});
  }
  // The rack's room (components/rack.rs): centered on the board's squares
  // (not its row labels, nor the unseen tiles beside it) when the rack
  // panel is right over or under the board panel, as wide as the room on
  // the narrower side of their middle; it slides off that middle only to
  // stay in the panel when that leaves less than LEAST_ROOM. Anywhere else
  // the room is the whole panel. A room ONE_ROW_ROOM wide or more has the
  // rack in one row with its arrows; a narrower one, two rows.
  const ONE_ROW_ROOM = 700, LEAST_ROOM = 400;
  function centerRack() {
    const dock = document.querySelector(".dock");
    const rack = dock && dock.querySelector(".rack-panel");
    if (!rack) return;
    const width = rack.clientWidth;
    let room = width, left = 0;
    const rackPanel = rack.closest(".dock-panel");
    const column = rackPanel && rackPanel.parentElement;
    const boardPanel = dock.querySelector('.dock-panel[data-panel="board"]');
    const board = boardPanel && boardPanel.querySelector(".board");
    if (board && column && boardPanel.parentElement === column) {
      const panels = [...column.children].filter((child) => child.matches(".dock-panel"));
      if (Math.abs(panels.indexOf(rackPanel) - panels.indexOf(boardPanel)) === 1) {
        const style = getComputedStyle(board);
        const labels = (parseFloat(style.gridTemplateColumns) || 0) + (parseFloat(style.columnGap) || 0);
        const box = board.getBoundingClientRect();
        const middle = (box.left + labels + box.right) / 2 - rack.getBoundingClientRect().left;
        room = Math.min(width, Math.max(LEAST_ROOM, 2 * Math.min(middle, width - middle)));
        left = Math.max(0, Math.min(middle - room / 2, width - room));
      }
    }
    const roomText = `${Math.round(room)}px`, leftText = `${Math.round(left)}px`;
    if (rack.style.getPropertyValue("--rack-room") !== roomText) rack.style.setProperty("--rack-room", roomText);
    if (rack.style.getPropertyValue("--rack-left") !== leftText) rack.style.setProperty("--rack-left", leftText);
    const rows = room >= ONE_ROW_ROOM ? "1" : "2";
    if (rack.dataset.rows !== rows) rack.dataset.rows = rows;
  }

  // Narrow windows: when the board's column would be left less than
  // MIN_BOARD (and the unseen tiles' strip beside the board) beside the
  // other columns at MIN_SIDE each, the columns
  // farthest from the board (the narrower first, then the right one) fold
  // into rails RAIL wide, until it has. A rail's names slide its column out
  // over the board, toward it; Keep open pins the column unfolded, and the
  // pin lasts until the window has room for it again.
  const MIN_BOARD = 400, MIN_SIDE = 340, RAIL = 34, SPLIT = 8;
  const pinned = new Set();
  let observedFolds = null;
  const folds = typeof MutationObserver === "function"
    ? new MutationObserver((records) => {
      if (records.some((record) => record.target.matches?.(".dock, .dock-column, .dock-stack"))) scheduleFit();
    })
    : null;
  function foldOrder(columns, board, keep) {
    const boardAt = columns.indexOf(board);
    const order = columns.filter((each) => each !== board && !keep(each));
    const weight = (each) => parseFloat(each.style.flexGrow) || 0;
    order.sort((one, other) =>
      Math.abs(columns.indexOf(other) - boardAt) - Math.abs(columns.indexOf(one) - boardAt)
      || weight(one) - weight(other)
      || columns.indexOf(other) - columns.indexOf(one));
    return order;
  }
  function chooseFolds(columns, board, room, keep) {
    const folded = new Set();
    let open = columns.length - 1;
    const area = board.querySelector(".board-unseen");
    const strip = area && area.querySelector(".unseen-strip");
    const beside = strip && (area.dataset.side === "left" || area.dataset.side === "right");
    const least = MIN_BOARD + (beside ? strip.getBoundingClientRect().width : 0);
    const need = () => least + open * MIN_SIDE + folded.size * RAIL + (columns.length - 1) * SPLIT;
    for (const each of foldOrder(columns, board, keep)) {
      if (need() <= room) break;
      folded.add(each);
      open -= 1;
    }
    return folded;
  }
  function fold() {
    const dock = document.querySelector(".dock");
    if (!dock) return;
    if (folds && dock !== observedFolds) {
      folds.disconnect();
      folds.observe(dock, {childList: true, subtree: true});
      observedFolds = dock;
    }
    if (active) return;
    const columns = [...dock.children].filter((child) => child.matches(".dock-column"));
    const board = columns.find((each) => each.querySelector('.dock-panel[data-panel="board"]'));
    let folded = new Set();
    if (board && !window.matchMedia("(max-width: 760px)").matches) {
      const style = getComputedStyle(dock);
      const room = dock.clientWidth - parseFloat(style.paddingLeft) - parseFloat(style.paddingRight);
      // A pin lasts while its column would fold without it.
      const unpinned = chooseFolds(columns, board, room, () => false);
      for (const key of [...pinned]) {
        if (!columns.some((each) => each.dataset.key === key && unpinned.has(each))) pinned.delete(key);
      }
      folded = chooseFolds(columns, board, room, (each) => pinned.has(each.dataset.key));
    } else {
      pinned.clear();
    }
    const boardAt = columns.indexOf(board);
    columns.forEach((each, at) => {
      const fold = folded.has(each);
      if (each.hasAttribute("data-folded") !== fold) {
        each.toggleAttribute("data-folded", fold);
        if (!fold) each.removeAttribute("data-open");
        fits = 0;
      }
      const side = at < boardAt ? "left" : "right";
      if (each.dataset.side !== side) each.dataset.side = side;
      const pin = pinned.has(each.dataset.key);
      if (each.hasAttribute("data-pinned") !== pin) each.toggleAttribute("data-pinned", pin);
    });
  }
  function closeFlyouts(except) {
    document.querySelectorAll(".dock-column[data-open]").forEach((each) => {
      if (each !== except) each.removeAttribute("data-open");
    });
  }
  document.addEventListener("click", (event) => {
    const item = event.target.closest?.(".rail-item");
    if (item) {
      const column = item.closest(".dock-column");
      if (!column) return;
      if (item.matches(".rail-pin")) {
        pinned.add(column.dataset.key);
        closeFlyouts();
      } else {
        closeFlyouts(column);
        column.setAttribute("data-open", "");
      }
      fits = 0;
      scheduleFit();
      return;
    }
    const unpin = event.target.closest?.(".dock-fold");
    if (unpin) {
      const column = unpin.closest(".dock-column");
      if (column) pinned.delete(column.dataset.key);
      fits = 0;
      scheduleFit();
    }
  });
  // A slid-out column goes back on a press anywhere else, or Escape.
  document.addEventListener("pointerdown", (event) => {
    const open = document.querySelector(".dock-column[data-open]");
    if (open && !open.contains(event.target)) closeFlyouts();
  }, true);

  window.addEventListener("resize", () => {
    fits = 0;
    scheduleFit();
  });
  // Reset layout turns fitting on without a resize; a moved panel or the
  // strip's new side changes the board's room, what folds and where the
  // rack goes. A cheap look now and then catches those.
  setInterval(scheduleFit, 1000);
  scheduleFit();

  // A double click on the strip's divider fits the strip to its tiles.
  document.addEventListener("dblclick", (event) => {
    const splitter = event.target.closest?.(".unseen-splitter");
    const area = splitter && splitter.closest(".board-unseen");
    if (!area) return;
    const side = area.dataset.side;
    report({kind: "unseenSize", across: side === "top" || side === "bottom", size: 0});
  });
  document.addEventListener("keydown", (event) => {
    if (active && event.key === "Escape") {
      event.stopPropagation();
      finish(event, false);
    } else if (event.key === "Escape" && document.querySelector(".dock-column[data-open]")) {
      event.stopPropagation();
      closeFlyouts();
    }
  }, true);
}
