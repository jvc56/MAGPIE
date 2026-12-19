// Keyboard shortcuts (src/shortcuts.rs), Quackle's where it has one: a key
// with Ctrl (or Cmd) or Alt, or a function key, anywhere on the page but in
// a dialog; the page's own use of the key (find, print, a new window) is
// prevented. The keys are window.magpieShortcutKeys, "ctrl+n" to "newGame",
// which the app sets, and sets again when they change (Help ▸ Keyboard
// shortcuts). Reports the action's name.
//   installShortcuts(report)

// The key an event is, as src/shortcuts.rs writes keys: Ctrl, Alt and
// Shift in that order, then the key in lower case, `+` as `=`. With Alt,
// letters and digits are the keys' own (Option on a Mac types others).
function shortcutKey(event) {
  let key = event.key.toLowerCase();
  const code = event.code || "";
  if (event.altKey && /^Key[A-Z]$/.test(code)) key = code.slice(3).toLowerCase();
  if (event.altKey && /^Digit[0-9]$/.test(code)) key = code.slice(5);
  if (key === "+") key = "=";
  const parts = [];
  if (event.ctrlKey || event.metaKey) parts.push("ctrl");
  if (event.altKey) parts.push("alt");
  // Shift is part of Ctrl++ on some layouts.
  if (event.shiftKey && key !== "=") parts.push("shift");
  parts.push(key);
  return parts.join("+");
}

// The keys a text box edits with, which a shortcut never takes from one.
const TEXT_EDITING_KEYS = new Set([
  "ctrl+z", "ctrl+shift+z", "ctrl+y", "ctrl+a", "ctrl+c", "ctrl+v", "ctrl+x",
  "ctrl+shift+v", "ctrl+backspace", "ctrl+delete", "ctrl+home", "ctrl+end",
  "ctrl+shift+home", "ctrl+shift+end", "ctrl+arrowleft", "ctrl+arrowright",
  "ctrl+shift+arrowleft", "ctrl+shift+arrowright", "ctrl+arrowup",
  "ctrl+arrowdown", "ctrl+shift+arrowup", "ctrl+shift+arrowdown",
]);

function installShortcuts(report) {
  // Which the last input was, a pointer or a key, for focus outlines
  // (main.css): WebKit counts a click on the board as reaching it by the
  // keyboard, once its typing arrow is gone.
  window.addEventListener("pointerdown", () => {
    document.documentElement.dataset.input = "pointer";
  }, true);
  window.addEventListener("keydown", () => {
    document.documentElement.dataset.input = "keys";
  }, true);
  // The element focused last outside a dialog, which a dialog closing
  // gives the focus back to (components/dialogs.rs): the board's typing
  // arrow, say, after a phony's dialog is cancelled.
  window.addEventListener("focusin", (event) => {
    const target = event.target;
    if (target instanceof HTMLElement && !target.closest(".dialog, .scrim")) {
      window.magpieFocusBefore = target;
    }
  }, true);
  window.addEventListener("keydown", (event) => {
    if (event.defaultPrevented || document.querySelector(".dialog")) return;
    const target = event.target;
    const typing = target instanceof HTMLElement && target.matches("input, textarea, select, [contenteditable]");
    const key = event.key.toLowerCase();
    // Shift+Enter or Ctrl+Enter commits, as on Quackle's board; a text
    // area keeps its own.
    if (key === "enter" && !event.altKey && (event.shiftKey || event.ctrlKey || event.metaKey)) {
      if (target instanceof HTMLElement && target.matches("textarea")) return;
      // Ctrl+Shift+Enter in the load box loads in a new tab (toolbar.rs).
      const loadBox = target instanceof HTMLElement && target.matches("input[aria-label='Game to load']");
      if (loadBox && event.shiftKey && (event.ctrlKey || event.metaKey)) return;
      event.preventDefault();
      report("commit");
      return;
    }
    if (["control", "alt", "shift", "meta"].includes(key)) return;
    const keys = window.magpieShortcutKeys || {};
    // Ctrl+Shift+B and Ctrl+Shift+F are First and Last too, fixed: Mac
    // laptops have no Home or End.
    const fixed = { "ctrl+shift+b": "first", "ctrl+shift+f": "last" };
    const action = keys[shortcutKey(event)] || fixed[shortcutKey(event)];
    if (!action) return;
    // Text being typed keeps its own editing keys: undo and redo, select
    // all, the clipboard, and moving or deleting by word or to either end.
    if (typing && TEXT_EDITING_KEYS.has(shortcutKey(event))) return;
    event.preventDefault();
    event.stopPropagation();
    report(action);
  }, true);
}
