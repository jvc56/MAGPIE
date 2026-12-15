// The workspace's panels (src/layout.rs): dragging a divider resizes the
// columns, or the panels in a column, and dragging a panel's header moves it
// beside another panel (by its grip, or its header's free space). A tab
// (History, Engine) is dragged by its name: beside a panel it
// becomes a box of its own, and on a box's tabs it joins them; a box of
// tabs dragged by its grip onto another's tabs, or onto the middle of a box
// of one tab (which shows no tab), joins them too. Like tile-drag.js, the module owns the pointer while
// it drags, shows the drop zone in an overlay of its own, and reports only
// the result, which the app saves and renders:
//   {kind: "columns", sizes: [px, ...]}            every column's width
//   {kind: "slots", column: n, sizes: [px, ...]}   a column's panels' heights
//   {kind: "move", panel, target, zone, tab, index} zone: above|below|left|right|tabs;
//                                                  tab: just that tab; index: among the tabs
//   {kind: "fit", sizes: [px, ...]}                every column's width, fitted to the window
// While a divider moves, the module sets the flex of the elements beside it;
// the app's next render sets the same.
function installDock(report) {
  const MIN_COLUMN = 120, MIN_PANEL = 48, DRAG_START = 5;
  // The least width a column keeps (src/layout.rs, PanelId::min_width),
  // or MIN_COLUMN.
  const columnMin = (column) => Number(column.dataset.min) || MIN_COLUMN;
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
  // On the middle of a box of one tab, which shows no tab, a tab (or a box
  // of tabs) joins it, after its tab.
  function middleDrop(panel, across, down) {
    const tabbed = active.kind === "tab" || active.panel.matches(".panel-tabs");
    if (!tabbed || panel === active.panel || !panel.matches(".panel-tabs")) return null;
    if (panel.querySelector(".panel-header .tabs")) return null;
    if (across < 0.3 || across > 0.7 || down < 0.3 || down > 0.7) return null;
    const rect = panel.getBoundingClientRect();
    const box = {
      left: rect.left + rect.width * 0.15, top: rect.top + rect.height * 0.15,
      width: rect.width * 0.7, height: rect.height * 0.7,
    };
    return {target: panel.dataset.panel, zone: "tabs", index: 1, box};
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
    const middle = middleDrop(panel, across, down);
    if (middle) return middle;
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

  function finish(event, commit) {
    if (!active) return;
    const previous = active;
    if (commit) {
      if (previous.kind === "resize") endResize();
      else endDrag();
    }
    // A divider let go of where it started, or cancelled, leaves the sizes
    // as the app last rendered them.
    if (previous.kind === "resize" && !(commit && previous.current)) {
      previous.items.forEach((item, at) => { item.style.flex = previous.original[at]; });
    } else if (previous.kind === "resize") {
      // The rack stays as tall as its content, whatever its divider was
      // dragged to (layout.rs slot_flex): the app renders the same flex
      // for it again, so it would keep the drag's weight, and after a
      // reset take the board's room.
      previous.items.forEach((item, at) => {
        if (item.dataset.panel === "rack") item.style.flex = previous.original[at];
      });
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
    else moveDrag(event);
  });
  document.addEventListener("pointerup", (event) => finish(event, true));
  document.addEventListener("pointercancel", (event) => finish(event, false));
  // While the layout follows the window (.dock[data-fit], src/layout.rs),
  // the board's column is as wide as the board is tall, so the board is as
  // big as the window's height lets it be: the board's area wider than tall
  // gives the difference to the other columns, and narrower takes it from
  // them, down to each one's least width (columnMin). A fit changes what
  // wraps (the unseen tiles, the rack), so it runs again until nothing
  // moves, at most MAX_FITS times a resize.
  // The fit runs on the frame after a change, and sets the columns' flex
  // itself, round after round within that frame until it settles; the app
  // hears the sizes once they have stayed put FIT_REPORT_MS, so a resize
  // isn't a render of the whole app (and a save of the settings) each
  // round, which made the board lag behind the window and jump about after
  // the window moved to another monitor.
  const FIT_SLACK = 2, MAX_FITS = 8, FIT_REPORT_MS = 400;
  let fits = 0, fitFrame = 0, fitReport = 0, observedDock = null, observedArea = null;
  const observer = typeof ResizeObserver === "function"
    ? new ResizeObserver(() => scheduleFit()) : null;
  function scheduleFit() {
    cancelAnimationFrame(fitFrame);
    fitFrame = requestAnimationFrame(() => {
      // The columns' top in the window, for the unseen tiles' default
      // height, which puts their divider halfway down (src/layout.rs).
      const stack = document.querySelector(".dock-column:not([data-folded]) > .dock-stack");
      const dockNow = document.querySelector(".dock");
      if (stack && dockNow) {
        const top = `${Math.round(stack.getBoundingClientRect().top)}px`;
        if (dockNow.style.getPropertyValue("--stack-top") !== top) dockNow.style.setProperty("--stack-top", top);
      }
      fold();
      for (let round = 0; round < MAX_FITS && fit(); round += 1) { /* again */ }
      centerRack();
      fitUnseen();
    });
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
  // One round of the fit: true when it moved the columns.
  function fit() {
    const dock = document.querySelector(".dock");
    if (!dock) return false;
    const panel = dock.querySelector('.dock-panel[data-panel="board"]');
    const area = panel && panel.querySelector(".board-area");
    watch(dock, area);
    if (active || !area || dock.dataset.fit !== "true" || fits >= MAX_FITS) return false;
    if (window.matchMedia("(max-width: 760px)").matches) return false;
    // A folded column keeps its share for when it unfolds.
    const all = [...dock.children].filter((child) => child.matches(".dock-column"));
    const columns = all.filter((each) => !each.hasAttribute("data-folded"));
    const column = panel.closest(".dock-column");
    const index = columns.indexOf(column);
    if (index < 0 || columns.length < 2) return false;
    const excess = area.clientWidth - area.clientHeight;
    // Settled: the next change gets its own fits.
    if (Math.abs(excess) <= FIT_SLACK) {
      fits = 0;
      return false;
    }
    const widths = columns.map((each) => each.getBoundingClientRect().width);
    const room = widths.reduce((sum, width) => sum + width, 0);
    const others = room - widths[index];
    const least = columns.reduce((sum, each, at) => at === index ? sum : sum + columnMin(each), 0);
    const most = room - least;
    const target = Math.max(MIN_COLUMN, Math.min(widths[index] - excess, most));
    if (Math.abs(target - widths[index]) <= FIT_SLACK || others <= 0) {
      fits = 0;
      return false;
    }
    const scale = (room - target) / others;
    const fitted = widths.map((width, at) => Math.round(at === index ? target : width * scale));
    const sizes = all.map((each) => {
      const at = columns.indexOf(each);
      return at < 0 ? (parseFloat(each.style.flexGrow) || MIN_COLUMN) : fitted[at];
    });
    fits += 1;
    all.forEach((each, at) => {
      const flex = `${sizes[at]} ${sizes[at]} 0px`;
      if (each.style.flex !== flex) each.style.flex = flex;
    });
    clearTimeout(fitReport);
    fitReport = setTimeout(() => report({kind: "fit", sizes}), FIT_REPORT_MS);
    return true;
  }
  // The rack's room (components/rack.rs): centered on the board's squares
  // (not its row labels) when the rack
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

  // The unseen tiles (components/side.rs) fit their panel: their groups,
  // a letter's tiles each, wrap as words do, at the largest size
  // (--unseen-fit) whose lines fit under the head, from the strip's
  // data-min-px to its data-max-px (Settings ▸ Appearance; UNSEEN_LEAST_PX
  // and UNSEEN_MOST_PX without them), scrolling below the least. Every
  // length in a group is in em, so its width is its width at one size
  // scaled: the groups are measured once, when the tiles
  // or their font change (data-measure, or a font loading), and the size
  // is then found by arithmetic, so resizing the window forces no layout.
  // Narrow screens scroll, at UNSEEN_NARROW_PX.
  const UNSEEN_LEAST_PX = 12, UNSEEN_MOST_PX = 28, UNSEEN_NARROW_PX = 20, UNSEEN_STEPS = 12;
  const UNSEEN_WIDTH_SLACK = 0.97, UNSEEN_SHRINKS = 4, UNSEEN_SHRINK = 0.94;
  const unseenWatched = new WeakSet();
  const unseenMeasures = new WeakMap();
  let unseenFrame = 0;
  const unseenObserver = typeof ResizeObserver === "function"
    ? new ResizeObserver(() => {
      cancelAnimationFrame(unseenFrame);
      unseenFrame = requestAnimationFrame(fitUnseen);
    })
    : null;
  if (document.fonts && document.fonts.addEventListener) {
    document.fonts.addEventListener("loadingdone", () => fitUnseen());
  }
  function measureUnseen(tiles) {
    const style = getComputedStyle(tiles);
    const size = parseFloat(style.fontSize) || UNSEEN_NARROW_PX;
    const groups = [...tiles.children].map((group) => group.getBoundingClientRect().width / size);
    const first = tiles.firstElementChild;
    return {
      key: tiles.dataset.measure,
      groups,
      gap: (parseFloat(style.columnGap) || 0) / size,
      rowGap: (parseFloat(style.rowGap) || 0) / size,
      line: first ? first.getBoundingClientRect().height / size : 1.2,
    };
  }
  // The height the groups take at `px` in `width`, wrapping as flex does.
  function unseenHeight(measure, px, width) {
    let lines = 0, run = 0;
    for (const em of measure.groups) {
      const groupWidth = em * px;
      if (lines > 0 && run + measure.gap * px + groupWidth <= width + 0.5) {
        run += measure.gap * px + groupWidth;
      } else {
        lines += 1;
        run = groupWidth;
        if (groupWidth > width + 0.5) return Infinity;
      }
    }
    return lines === 0 ? 0 : lines * measure.line * px + (lines - 1) * measure.rowGap * px;
  }
  function fitUnseen() {
    const narrow = window.matchMedia("(max-width: 760px)").matches;
    for (const strip of document.querySelectorAll(".unseen-strip")) {
      const body = strip.closest(".dock-body");
      const tiles = strip.querySelector(".unseen-tiles");
      if (!body || !tiles) continue;
      if (unseenObserver && !unseenWatched.has(body)) {
        unseenWatched.add(body);
        unseenObserver.observe(body);
      }
      const least = parseFloat(strip.dataset.minPx) || UNSEEN_LEAST_PX;
      const most = Math.max(least, parseFloat(strip.dataset.maxPx) || UNSEEN_MOST_PX);
      let px = Math.min(most, Math.max(least, UNSEEN_NARROW_PX));
      if (!narrow) {
        // Measured again when the tiles change, or when the first group's
        // width isn't what the measure says at its size: a font that
        // loaded since, or a zoom.
        let measure = unseenMeasures.get(tiles);
        const first = tiles.firstElementChild;
        const stale = !measure || measure.key !== tiles.dataset.measure
          || (first && measure.groups.length > 0 && Math.abs(first.getBoundingClientRect().width
            - measure.groups[0] * (parseFloat(getComputedStyle(tiles).fontSize) || UNSEEN_NARROW_PX)) > 1);
        if (stale) {
          measure = measureUnseen(tiles);
          unseenMeasures.set(tiles, measure);
        }
        const style = getComputedStyle(strip);
        const head = strip.querySelector(".unseen-head");
        const width = body.clientWidth - parseFloat(style.paddingLeft) - parseFloat(style.paddingRight);
        const height = body.clientHeight - parseFloat(style.paddingTop) - parseFloat(style.paddingBottom)
          - (head ? head.offsetHeight + (parseFloat(style.rowGap) || 0) : 0);
        // A little slack: text doesn't scale quite linearly (its advances
        // round at each size), so a full line could otherwise wrap.
        const roomy = width * UNSEEN_WIDTH_SLACK - 2;
        const fits = (size) => unseenHeight(measure, size, roomy) <= height;
        if (fits(most)) {
          px = most;
        } else {
          let low = least, high = most;
          for (let step = 0; step < UNSEEN_STEPS; step += 1) {
            const middle = (low + high) / 2;
            if (fits(middle)) low = middle;
            else high = middle;
          }
          px = low;
        }
      }
      const text = `${px.toFixed(1)}px`;
      if (strip.style.getPropertyValue("--unseen-fit") !== text) {
        strip.style.setProperty("--unseen-fit", text);
        // Checked once laid out at the new size, a step smaller while the
        // tiles still overflow (a layout each, only when the size moved).
        if (!narrow) {
          const style = getComputedStyle(strip);
          const head = strip.querySelector(".unseen-head");
          const room = body.clientHeight - parseFloat(style.paddingTop) - parseFloat(style.paddingBottom)
            - (head ? head.offsetHeight + (parseFloat(style.rowGap) || 0) : 0);
          for (let tries = 0; tries < UNSEEN_SHRINKS && tiles.offsetHeight > room + 1 && px > least; tries += 1) {
            px = Math.max(least, px * UNSEEN_SHRINK);
            strip.style.setProperty("--unseen-fit", `${px.toFixed(1)}px`);
          }
        }
      }
    }
  }

  // Narrow windows: when the board's column would be left less than
  // MIN_BOARD beside the other columns at their least widths (columnMin),
  // the columns farthest from the board (the narrower first, then the right
  // one) fold into rails RAIL wide, until it has. A rail's names slide its
  // column out over the board, toward it; Keep open pins the column
  // unfolded, and the pin lasts until the window has room for it again.
  const MIN_BOARD = 400, RAIL = 34, SPLIT = 8;
  const pinned = new Set();
  let observedFolds = null;
  const folds = typeof MutationObserver === "function"
    ? new MutationObserver((records) => {
      if (records.some((record) => record.target.matches?.(".dock, .dock-column, .dock-stack"))) scheduleFit();
      // The unseen tiles changed, or their bounds did: fitted again.
      else if (records.some((record) => record.type === "attributes")) {
        cancelAnimationFrame(unseenFrame);
        unseenFrame = requestAnimationFrame(fitUnseen);
      }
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
    const others = columns.filter((each) => each !== board);
    const need = () => MIN_BOARD
      + others.reduce((sum, each) => sum + (folded.has(each) ? RAIL : columnMin(each)), 0)
      + (columns.length - 1) * SPLIT;
    for (const each of foldOrder(columns, board, keep)) {
      if (need() <= room) break;
      folded.add(each);
    }
    return folded;
  }
  function fold() {
    const dock = document.querySelector(".dock");
    if (!dock) return;
    if (folds && dock !== observedFolds) {
      folds.disconnect();
      folds.observe(dock, {childList: true, subtree: true, attributes: true,
        attributeFilter: ["data-measure", "data-min-px", "data-max-px"]});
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
  // Reset layout turns fitting on without a resize; a moved panel changes
  // the board's room, what folds and where the rack goes. A cheap look now
  // and then catches those.
  setInterval(scheduleFit, 1000);
  scheduleFit();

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
