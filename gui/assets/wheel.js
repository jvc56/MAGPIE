// The mouse wheel's scrolling, done by the page (Linux desktop): each turn
// of the wheel is added to the scroll of the box under the pointer, and
// once a frame the turns that came are applied at once. WebKitGTK animates
// each turn itself, and turns that come faster than its animations pile
// up, so a fast scroll crawls on after the wheel stops; with no animation
// and one scroll a frame, a burst of turns costs one frame's work and stops
// with the wheel. It does what the webview's own scrolling does otherwise:
// the box nearest the pointer that can still move that way scrolls, and
// the page's boxes around it once it is at its end. Ctrl+wheel (zoom) is
// left alone. e2e/tests/wheel.spec.js checks it.
(() => {
  if (window.__magpieWheel) {
    return;
  }
  window.__magpieWheel = true;

  // A line of a wheel that counts in lines, in pixels, as WebKit's own.
  const LINE_PX = 40;
  // The turns not yet applied, by box: [left, top] in pixels.
  const pending = new Map();
  let frame = 0;

  const scrolls = (overflow) => overflow === "auto" || overflow === "scroll" || overflow === "overlay";

  // Whether `box` can move by `delta` along one axis, from where it is
  // and the turns it has waiting.
  const room = (delta, position, client, size, overflow, root) => {
    if (delta === 0 || size <= client + 1 || !(root || scrolls(overflow))) {
      return false;
    }
    return delta < 0 ? position > 0 : position + client < size - 1;
  };

  const canScroll = (box, left, top) => {
    const root = box === document.scrollingElement;
    const style = getComputedStyle(box);
    const [waitingLeft, waitingTop] = pending.get(box) || [0, 0];
    return (
      room(top, box.scrollTop + waitingTop, box.clientHeight, box.scrollHeight, style.overflowY, root) ||
      room(left, box.scrollLeft + waitingLeft, box.clientWidth, box.scrollWidth, style.overflowX, root)
    );
  };

  const apply = () => {
    frame = 0;
    for (const [box, [left, top]] of pending) {
      if (box.isConnected) {
        box.scrollLeft += left;
        box.scrollTop += top;
      }
    }
    pending.clear();
  };

  addEventListener(
    "wheel",
    (event) => {
      if (event.defaultPrevented || event.ctrlKey) {
        return;
      }
      const scale = event.deltaMode === 1 ? LINE_PX : event.deltaMode === 2 ? innerHeight : 1;
      const left = event.deltaX * scale;
      const top = event.deltaY * scale;
      if (left === 0 && top === 0) {
        return;
      }
      let box = event.target instanceof Element ? event.target : document.scrollingElement;
      for (; box; box = box.parentElement) {
        if (canScroll(box, left, top)) {
          break;
        }
      }
      if (!box) {
        return;
      }
      event.preventDefault();
      const [waitingLeft, waitingTop] = pending.get(box) || [0, 0];
      pending.set(box, [waitingLeft + left, waitingTop + top]);
      if (!frame) {
        frame = requestAnimationFrame(apply);
      }
    },
    { passive: false },
  );
})();
