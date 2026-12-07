// Tile dragging (MAGPIE_GUI_PLAN.md §6.1), ported from wasmentry/tile-drag.mjs.
// Pointer events give mouse, pen and touch the same gesture. The module owns
// pointer capture, the drag ghost, hit-testing, auto-scroll and swallowing the
// click after a drag; it reports only drops, to the app, and never changes the
// page Dioxus owns: its classes go on body, the ghost and the caret.
//
// Sources: a rack tile ([data-rack-index]) or a tile being placed
// (.square.draft). Targets: an empty square, or the rack.
// installTileDrag(onDrop) calls onDrop({source, target}) with
//   source: {rack: index} or {square: [row, col]}
//   target: {square: [row, col]} or {rack: true}
function installTileDrag(onDrop) {
  let drag = null, suppressClick = false, scrollFrame = 0, target = null;
  const caret = document.createElement("div");
  caret.className = "drag-caret";
  caret.setAttribute("aria-hidden", "true");
  caret.hidden = true;
  document.body.append(caret);
  const highlight = document.createElement("div");
  highlight.className = "drag-highlight";
  highlight.setAttribute("aria-hidden", "true");
  highlight.hidden = true;
  document.body.append(highlight);

  function sourceFor(element) {
    const rackTile = element.closest?.("[data-rack-index]");
    if (rackTile && rackTile.closest(".rack")) {
      return {element: rackTile, value: {rack: Number(rackTile.dataset.rackIndex)}};
    }
    const square = element.closest?.(".square.draft");
    if (square) {
      return {element: square, value: {square: [Number(square.dataset.row), Number(square.dataset.col)]}};
    }
    return null;
  }
  function targetFor(x, y, source) {
    const element = document.elementFromPoint(x, y);
    if (!element) return null;
    const square = element.closest(".square");
    if (square) {
      const open = !square.classList.contains("tile") || square === source.element;
      return open && square !== source.element
        ? {element: square, value: {square: [Number(square.dataset.row), Number(square.dataset.col)]}}
        : null;
    }
    const rack = element.closest(".rack-bar");
    if (rack && source.value.square) return {element: document.querySelector(".rack") || rack, value: {rack: true}};
    return null;
  }
  function clearTarget() {
    highlight.hidden = true;
    caret.hidden = true;
    target = null;
  }
  function cleanup() {
    const previous = drag;
    drag = null;
    cancelAnimationFrame(scrollFrame);
    clearTarget();
    previous?.ghost?.remove();
    document.body.classList.remove("tile-dragging");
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
    const {x, y, source, ghost, offsetX, offsetY, touch} = drag;
    ghost.style.left = `${x - offsetX}px`;
    ghost.style.top = `${y - offsetY - (touch ? 36 : 0)}px`;
    clearTarget();
    target = targetFor(x, y, source);
    if (target) {
      const rect = target.element.getBoundingClientRect();
      Object.assign(highlight.style, {left: `${rect.left}px`, top: `${rect.top}px`, width: `${rect.width}px`, height: `${rect.height}px`});
      highlight.hidden = false;
    }
    ghost.classList.toggle("invalid-drop", !target);
  }
  function autoScroll() {
    if (!drag?.moved) return;
    // Reach the upper board or the rack on short phone screens without letting go.
    const margin = 48;
    const delta = drag.y < margin ? -Math.ceil((margin - drag.y) / 4)
      : drag.y > innerHeight - margin ? Math.ceil((drag.y - innerHeight + margin) / 4) : 0;
    if (delta) { window.scrollBy(0, delta); update(); }
    scrollFrame = requestAnimationFrame(autoScroll);
  }
  function start(event) {
    if (drag || event.isPrimary === false || event.button !== 0) return;
    suppressClick = false;
    const source = sourceFor(event.target);
    if (!source) return;
    const rect = source.element.getBoundingClientRect();
    drag = {source, id: event.pointerId, x: event.clientX, y: event.clientY,
      startX: event.clientX, startY: event.clientY, offsetX: event.clientX - rect.left,
      offsetY: event.clientY - rect.top, width: rect.width, height: rect.height,
      touch: event.pointerType === "touch", moved: false};
  }
  function move(event) {
    if (!drag || event.pointerId !== drag.id) return;
    drag.x = event.clientX; drag.y = event.clientY;
    if (!drag.moved && Math.hypot(drag.x - drag.startX, drag.y - drag.startY) < (drag.touch ? 8 : 5)) return;
    event.preventDefault();
    if (!drag.moved) {
      drag.moved = true;
      // Capture keeps the gesture when the pointer leaves the window; a
      // pointer the browser doesn't track (a synthetic one) still drags.
      try { document.documentElement.setPointerCapture(drag.id); } catch (error) {}
      const element = drag.source.element;
      const style = getComputedStyle(element);
      const ghost = element.cloneNode(true);
      ghost.removeAttribute("id");
      ghost.removeAttribute("data-rack-index");
      ghost.tabIndex = -1;
      ghost.setAttribute("aria-hidden", "true");
      ghost.className = "drag-tile";
      Object.assign(ghost.style, {width: `${drag.width}px`, height: `${drag.height}px`,
        background: style.backgroundColor, color: style.color, fontSize: style.fontSize});
      drag.ghost = ghost;
      document.body.append(ghost);
      document.body.classList.add("tile-dragging");
      scrollFrame = requestAnimationFrame(autoScroll);
    }
    update();
  }
  function finish(event) {
    if (!drag || event.pointerId !== drag.id) return;
    // Pointerup can be the first event at the final coordinate.
    drag.x = event.clientX; drag.y = event.clientY;
    update();
    const dropTarget = target;
    const previous = cleanup();
    if (!previous.moved) return;
    suppressClick = true;
    if (dropTarget) onDrop({source: previous.source.value, target: dropTarget.value});
  }
  document.addEventListener("pointerdown", (event) => { if (!drag) suppressClick = false; }, true);
  document.addEventListener("pointerdown", start);
  document.addEventListener("pointermove", move, {passive: false});
  document.addEventListener("pointerup", finish);
  document.addEventListener("pointercancel", (event) => { if (event.pointerId === drag?.id) cancel(); });
  document.addEventListener("dragstart", (event) => { if (sourceFor(event.target)) event.preventDefault(); });
  // The click a drag ends with would tap the square or tile under it.
  document.addEventListener("click", (event) => {
    if (!suppressClick || event.detail === 0) return;
    suppressClick = false;
    event.preventDefault(); event.stopImmediatePropagation();
  }, true);
  document.addEventListener("keydown", (event) => {
    if (drag && event.key === "Escape") {
      cancel(); event.preventDefault(); event.stopImmediatePropagation();
    }
  }, true);
  window.addEventListener("blur", cancel);
  window.addEventListener("resize", cancel);
  document.addEventListener("visibilitychange", () => { if (document.hidden) cancel(); });
}
