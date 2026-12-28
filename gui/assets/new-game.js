// The New game dialog's top stays where it is and the dialog grows down
// (main.css), so the button just clicked stays under the pointer. Scrolled
// down, in a short window, a form that got shorter would still scroll back
// under it: this keeps the form as tall as what is scrolled to, until it
// is scrolled up.
//   holdNewGameDialog()

function holdNewGameDialog() {
  const dialog = document.querySelector(".new-game-dialog");
  const form = dialog?.querySelector("form");
  if (!form) return;
  const hold = () => {
    const above = dialog.scrollTop;
    if (above <= 0) {
      form.style.minHeight = "";
      return;
    }
    const rest = dialog.scrollHeight - form.offsetHeight;
    form.style.minHeight = `${Math.ceil(above + dialog.clientHeight - rest)}px`;
  };
  // Before the click changes the form.
  dialog.addEventListener("click", hold, true);
  dialog.addEventListener("scroll", hold);
}
