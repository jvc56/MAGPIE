// Keyboard shortcuts (src/shortcuts.rs), Quackle's where it has one: a key
// with Ctrl (or Cmd) or Alt, or a function key, anywhere on the page but in
// a dialog; the page's own use of the key (find, print, a new window) is
// prevented. The keys are window.magpieShortcutKeys, "ctrl+n" to "newGame",
// which the app sets, and sets again when they change (Help ▸ Keyboard
// shortcuts). Reports the action's name.
//   installShortcuts(report)
//
// Where the app's menus are in the menu bar (macOS, src/menus.rs), a key
// reaches the page before the menu bar, and one whose default is prevented
// never reaches it: so a shortcut acts once, here, though its menu item
// shows the key too. window.magpieMenuKeys, "ctrl+n" to true, are the menu
// items' keys that a dialog keeps from the menu bar, since shortcuts are off
// in a dialog.

// The key an event is, as src/shortcuts.rs writes keys: Ctrl, Alt and
// Shift in that order, then the key in lower case, `+` as `=`. With Alt,
// letters and digits are the keys' own (Option on a Mac types others).
// Ctrl is Ctrl or ⌘; `exact`, the Control key is "control", as a Mac's
// shortcut may have it apart from ⌘ (Sim's ⌃M, since ⌘M minimizes):
// elsewhere no shortcut has "control", and Ctrl matches as "ctrl".
function shortcutKey(event, exact) {
  let key = event.key.toLowerCase();
  const code = event.code || "";
  if (event.altKey && /^Key[A-Z]$/.test(code)) key = code.slice(3).toLowerCase();
  if (event.altKey && /^Digit[0-9]$/.test(code)) key = code.slice(5);
  if (key === "+") key = "=";
  const parts = [];
  if (event.metaKey || (event.ctrlKey && !exact)) parts.push("ctrl");
  if (event.ctrlKey && exact) parts.push("control");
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

// Whether the rack's box or the move box leaves a text editing key to the
// game. The rack's box takes the keyboard after each move, so Undo in it
// while it is empty is the move's, as a challenge bonus is, and Copy with
// none of its text selected is the play's.
function gameTakesKey(target, action) {
  if (!target.matches("#rack-input, #move")) return false;
  if (action === "undo") return target.value === "";
  if (action === "copyMove") return target.selectionStart === target.selectionEnd;
  return action === "bonusUp";
}

// The play a note's box asks for by its number in the list, $3, right
// before the cursor (src/notes.rs): its number, or null.
function notePlayNumber(target) {
  if (!(target instanceof HTMLTextAreaElement) || !target.matches(".note-text")) return null;
  if (target.selectionStart !== target.selectionEnd) return null;
  const asked = /\$([0-9]{1,4})$/.exec(target.value.slice(0, target.selectionStart));
  return asked && asked[1];
}

// Writes `play` in place of the $`number` before the cursor, as if typed, so
// that the box's own Undo takes it back.
window.magpieWriteNotePlay = (number, play) => {
  const area = document.activeElement;
  if (notePlayNumber(area) !== number) return;
  const end = area.selectionEnd;
  const start = end - number.length - 1;
  area.setSelectionRange(start, end);
  if (!document.execCommand("insertText", false, play)) {
    area.setRangeText(play, start, end, "end");
    area.dispatchEvent(new Event("input", { bubbles: true }));
  }
};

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
    if (event.defaultPrevented) return;
    if (document.querySelector(".dialog")) {
      // A dialog keeps a menu item's key (⌘N, or Sim's ⌃M) from the menu
      // bar; Control+N stays the text's own.
      if ((window.magpieMenuKeys || {})[shortcutKey(event, true)]) event.preventDefault();
      return;
    }
    const target = event.target;
    const typing = target instanceof HTMLElement && target.matches("input, textarea, select, [contenteditable]");
    const key = event.key.toLowerCase();
    // Shift+Enter or Ctrl+Enter commits, as on Quackle's board; a text
    // area keeps its own, but for the notes' Ctrl+Enter.
    if (key === "enter" && !event.altKey && (event.shiftKey || event.ctrlKey || event.metaKey)) {
      if (target instanceof HTMLElement && target.matches("textarea") &&
          (event.shiftKey || !target.matches(".note-text"))) return;
      // Ctrl+Shift+Enter in the load box loads in a new tab (toolbar.rs).
      const loadBox = target instanceof HTMLElement && target.matches("input[data-load-box]");
      if (loadBox && event.shiftKey && (event.ctrlKey || event.metaKey)) return;
      event.preventDefault();
      report("commit");
      return;
    }
    if (["control", "alt", "shift", "meta"].includes(key)) return;
    // Tab after $3 in a note writes the list's 3rd play.
    if (key === "tab" && !event.shiftKey && !event.altKey && !event.ctrlKey && !event.metaKey) {
      const number = notePlayNumber(target);
      if (number !== null) {
        event.preventDefault();
        report(`notePlay:${number}`);
        return;
      }
    }
    const keys = window.magpieShortcutKeys || {};
    // Ctrl+Shift+B and Ctrl+Shift+F are First and Last too, fixed: Mac
    // laptops have no Home or End.
    const fixed = { "ctrl+shift+b": "first", "ctrl+shift+f": "last" };
    // The key as it is (⌃M on a Mac), else with Control as Ctrl.
    const action = keys[shortcutKey(event, true)] || keys[shortcutKey(event)] || fixed[shortcutKey(event)];
    if (!action) return;
    // Text being typed keeps its own editing keys: undo and redo, select
    // all, the clipboard, and moving or deleting by word or to either end.
    if (typing && TEXT_EDITING_KEYS.has(shortcutKey(event)) && !gameTakesKey(target, action)) return;
    // Text selected anywhere on the page is what Copy copies.
    if (action === "copyMove" && !(window.getSelection()?.isCollapsed ?? true)) return;
    event.preventDefault();
    event.stopPropagation();
    report(action);
  }, true);
}
