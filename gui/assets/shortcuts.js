// Keyboard shortcuts (src/shortcuts.rs), Quackle's where it has one. Ctrl or
// Cmd with a key, anywhere on the page but in a dialog; the page's own use
// of the key (find, print, a new window) is prevented. Reports the action's
// name.
//   installShortcuts({quit}, report): quit, whether Ctrl+Q quits the app
function installShortcuts(options, report) {
  const keys = {
    n: "newGame", o: "open", s: "save", g: "generate", i: "commit", t: "commitTop",
    p: "pause", r: "drawRack", j: "shuffle", k: "sort", b: "back", f: "forward", home: "first", end: "last",
    "=": "textLarger", "+": "textLarger", "-": "textSmaller", "0": "textNormal",
  };
  if (options.quit) keys.q = "quit";
  window.addEventListener("keydown", (event) => {
    if (event.defaultPrevented || event.altKey || document.querySelector(".dialog")) return;
    const target = event.target;
    const typing = target instanceof HTMLElement && target.matches("input, textarea, select, [contenteditable]");
    const key = event.key.toLowerCase();
    // Shift+Enter or Ctrl+Enter commits, as on Quackle's board; a text
    // area keeps its own.
    if (key === "enter" && (event.shiftKey || event.ctrlKey || event.metaKey)) {
      if (target instanceof HTMLElement && target.matches("textarea")) return;
      event.preventDefault();
      report("commit");
      return;
    }
    if (!(event.ctrlKey || event.metaKey)) return;
    // Shift is part of Ctrl++ on some layouts; no other shortcut takes it.
    if (event.shiftKey && key !== "+") return;
    const action = keys[key];
    if (!action) return;
    // Ctrl+Home and Ctrl+End move within text being typed.
    if (typing && (key === "home" || key === "end")) return;
    event.preventDefault();
    event.stopPropagation();
    report(action);
  }, true);
}
