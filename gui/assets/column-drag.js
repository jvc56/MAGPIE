// Moving the Moves and Sim lists' columns by their headings (play_columns.rs).
// Pointer events give mouse, pen and touch the same gesture. The module owns
// the ghost, the veil over the column dragged, the line where it would go,
// scrolling a wide table sideways, and swallowing the click a drag ends with,
// which would sort by the column. It reports only drops, and never changes
// the page Dioxus owns.
//
// A column's headings carry its key in data-column: a sim's plies are several
// headings of one column, side by side, which move together.
// installColumnDrag(onDrop) calls onDrop({column, target, after}): the column
// goes just before the target one, or just after it.
function installColumnDrag(onDrop) {
  let drag = null, suppressClick = false, scrollFrame = 0, target = null;
  const overlay = (name) => {
    const element = document.createElement("div");
    element.className = name;
    element.setAttribute("aria-hidden", "true");
    element.hidden = true;
    document.body.append(element);
    return element;
  };
  const caret = overlay("drag-caret");
  const veil = overlay("column-veil");
  const ghost = overlay("column-ghost");

  const tableOf = () => document.getElementById("choices-table");
  // The columns as they are now, left to right: a running sim draws the
  // table again under a drag.
  function columnsNow() {
    const columns = [];
    for (const heading of tableOf()?.querySelectorAll("th[data-column]") ?? []) {
      const {left, right} = heading.getBoundingClientRect();
      const last = columns[columns.length - 1];
      if (last?.key === heading.dataset.column) {
        last.right = right;
      } else {
        columns.push({key: heading.dataset.column, left, right});
      }
    }
    // The last takes the room left over: only its text's width counts.
    const last = columns[columns.length - 1];
    if (last && drag) last.right = Math.min(last.right, last.left + drag.lastWidth);
    return columns;
  }
  // The last column's width without the room left over: its widest text's.
  function lastColumnWidth() {
    const table = tableOf();
    const heading = [...(table?.querySelectorAll("th[data-column]") ?? [])].pop();
    if (!heading) return 0;
    const first = table.querySelector(`th[data-column="${heading.dataset.column}"]`);
    const start = first.getBoundingClientRect().left;
    let right = start + 40;
    const range = document.createRange();
    const rows = [...table.rows].filter((row) => row.cells.length > heading.cellIndex).slice(0, 40);
    for (const row of rows) {
      const cell = row.cells[heading.cellIndex];
      range.selectNodeContents(cell.querySelector(".play-text") ?? cell);
      right = Math.max(right, range.getBoundingClientRect().right);
    }
    return right - start + 8;
  }
  function hideAll() {
    caret.hidden = veil.hidden = ghost.hidden = true;
    target = null;
  }
  function cleanup() {
    const previous = drag;
    drag = null;
    cancelAnimationFrame(scrollFrame);
    hideAll();
    document.body.classList.remove("column-dragging");
    const capture = document.documentElement;
    try {
      if (previous && capture.hasPointerCapture(previous.id)) capture.releasePointerCapture(previous.id);
    } catch (error) {}
    return previous;
  }
  function cancel() {
    if (drag?.moved) suppressClick = true;
    cleanup();
  }
  function update() {
    if (!drag?.moved) return;
    const columns = columnsNow();
    const from = columns.findIndex((column) => column.key === drag.key);
    const view = tableOf()?.closest(".table-scroll")?.getBoundingClientRect();
    if (from < 0 || !view) { cancel(); return; }
    hideAll();
    ghost.textContent = drag.label;
    Object.assign(ghost.style, {left: `${drag.x + 10}px`, top: `${drag.y + 12}px`});
    ghost.hidden = false;
    const bottom = Math.min(view.bottom, tableOf().getBoundingClientRect().bottom);
    const height = bottom - view.top;
    const own = columns[from];
    const [left, right] = [Math.max(own.left, view.left), Math.min(own.right, view.right)];
    if (right > left) {
      Object.assign(veil.style, {left: `${left}px`, top: `${view.top}px`, width: `${right - left}px`, height: `${height}px`});
      veil.hidden = false;
    }
    // Let go off the list, it stays where it was.
    const inside = drag.x >= view.left && drag.x <= view.right && drag.y >= view.top - 24 && drag.y <= view.bottom;
    ghost.classList.toggle("off", !inside);
    if (!inside) return;
    // The last column whose middle the pointer has passed goes before it.
    let slot = 0;
    while (slot < columns.length && drag.x > (columns[slot].left + Math.min(columns[slot].right, view.right)) / 2) slot++;
    if (slot === from || slot === from + 1) return;
    const after = slot === columns.length;
    const beside = columns[after ? slot - 1 : slot];
    const edge = after ? Math.min(beside.right, view.right - 3) : beside.left;
    target = {column: drag.key, target: beside.key, after};
    Object.assign(caret.style, {left: `${edge - 1}px`, top: `${view.top}px`, height: `${height}px`});
    caret.hidden = edge < view.left - 2 || edge > view.right;
  }
  function autoScroll() {
    if (!drag?.moved) return;
    const scroller = tableOf()?.closest(".table-scroll");
    if (scroller && scroller.scrollWidth > scroller.clientWidth) {
      const {left, right} = scroller.getBoundingClientRect();
      const margin = 32;
      const delta = drag.x < left + margin ? -6 : drag.x > right - margin ? 6 : 0;
      if (delta) { scroller.scrollLeft += delta; update(); }
    }
    if (drag) scrollFrame = requestAnimationFrame(autoScroll);
  }
  function start(event) {
    if (drag || event.isPrimary === false || event.button !== 0) return;
    const heading = event.target.closest?.("#choices-table th[data-column]");
    if (!heading) return;
    drag = {key: heading.dataset.column, label: heading.dataset.label || heading.textContent, id: event.pointerId,
      x: event.clientX, y: event.clientY, startX: event.clientX, startY: event.clientY,
      touch: event.pointerType === "touch", moved: false};
  }
  function move(event) {
    if (!drag || event.pointerId !== drag.id) return;
    drag.x = event.clientX; drag.y = event.clientY;
    if (!drag.moved && Math.hypot(drag.x - drag.startX, drag.y - drag.startY) < (drag.touch ? 8 : 5)) return;
    event.preventDefault();
    if (!drag.moved) {
      drag.moved = true;
      drag.lastWidth = lastColumnWidth();
      // Capture keeps the gesture when the pointer leaves the window.
      try { document.documentElement.setPointerCapture(drag.id); } catch (error) {}
      document.body.classList.add("column-dragging");
      scrollFrame = requestAnimationFrame(autoScroll);
    }
    update();
  }
  function finish(event) {
    if (!drag || event.pointerId !== drag.id) return;
    drag.x = event.clientX; drag.y = event.clientY;
    update();
    const drop = target;
    const previous = cleanup();
    if (!previous?.moved) return;
    suppressClick = true;
    if (drop) onDrop(drop);
  }
  document.addEventListener("pointerdown", () => { if (!drag) suppressClick = false; }, true);
  document.addEventListener("pointerdown", start);
  document.addEventListener("pointermove", move, {passive: false});
  document.addEventListener("pointerup", finish);
  document.addEventListener("pointercancel", (event) => { if (event.pointerId === drag?.id) cancel(); });
  document.addEventListener("click", (event) => {
    if (!suppressClick || event.detail === 0) return;
    suppressClick = false;
    event.preventDefault(); event.stopImmediatePropagation();
  }, true);
  document.addEventListener("keydown", (event) => {
    if (drag?.moved && event.key === "Escape") {
      cancel(); event.preventDefault(); event.stopImmediatePropagation();
    }
  }, true);
  window.addEventListener("blur", cancel);
  document.addEventListener("visibilitychange", () => { if (document.hidden) cancel(); });
}
