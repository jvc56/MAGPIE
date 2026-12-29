import { expect } from "@playwright/test";
import AxeBuilder from "@axe-core/playwright";

// Settings a test starts from, as the app saves them: word maps aren't
// built by themselves, as each test's fresh browser would build CSW24's
// again, minutes of work no test is about. Version 21 is the settings
// version they are written in, so no upgrade for an older one runs on them.
const TEST_SETTINGS = JSON.stringify({ version: 22, buildWordmaps: false });

// Opens the app and waits for the engine's first game. Settings a test
// saved stay as they are when it reloads.
export async function openApp(page) {
  await page.addInitScript((settings) => {
    if (!localStorage.getItem("magpiedx/settings.json")) {
      localStorage.setItem("magpiedx/settings.json", settings);
    }
  }, TEST_SETTINGS);
  await page.goto("./");
  await expect(page.locator("footer.status")).toContainText("Turn", { timeout: 60_000 });
}

// The WCAG 2.1 A and AA rules axe-core checks, on the page as it is.
export async function expectNoAxeViolations(page, view) {
  const results = await new AxeBuilder({ page })
    .withTags(["wcag2a", "wcag2aa", "wcag21a", "wcag21aa"])
    .analyze();
  const summary = results.violations.map((violation) =>
    `${violation.id} (${violation.impact}): ${violation.help}\n` +
    violation.nodes.slice(0, 5).map((node) => `    ${node.target.join(" ")}: ${node.failureSummary.split("\n").slice(1).join("; ")}`).join("\n"));
  expect(summary, `axe-core on ${view}`).toEqual([]);
}

// The rack's box: the text box, not the Rack panel around it, whose name
// is the same.
export function rackInput(page) {
  return page.getByRole("textbox", { name: "Rack", exact: true });
}

// Types the rack in its box, which shows in the tiles' place while the
// rack is empty, or once "Type the rack" opens it.
export async function setRack(page, rack) {
  const input = rackInput(page);
  if (!(await input.isVisible())) {
    await page.getByRole("button", { name: "Type the rack" }).click();
  }
  await input.fill(rack);
  // Nothing is analyzed while the box is being typed in: Enter puts the
  // rack in, and the tab shown analyzes it.
  await input.press("Enter");
}

// Opens a menu in the top row and picks an item from it.
export async function pickMenuItem(page, menu, item) {
  await page.getByRole("button", { name: menu, exact: true }).click();
  await page.getByRole("menuitem", { name: item, exact: true }).click();
}

// Opens Settings at a section: from the list, or a phone's menu.
export async function openSettings(page, section) {
  if (!(await page.getByRole("dialog", { name: "Settings" }).isVisible())) {
    await page.getByRole("button", { name: "Settings", exact: true }).click();
  }
  const menu = page.locator(".settings-section-menu");
  if (await menu.isVisible()) {
    await menu.selectOption({ label: section });
  } else {
    await page.locator(".settings-nav").getByRole("button", { name: section, exact: true }).click();
  }
  await expect(page.locator(".settings-pane h3").first()).toHaveText(section);
}

// The focused element's accessible name, roughly: its label or its text.
function focusedName(page) {
  return page.evaluate(() => {
    const element = document.activeElement;
    if (!element || element === document.body) {
      return "";
    }
    // Its text, as a screen reader names it: without what is aria-hidden
    // (a menu item's shortcut keys).
    const shown = (node) => {
      if (node.nodeType === Node.TEXT_NODE) {
        return node.textContent;
      }
      if (node.nodeType !== Node.ELEMENT_NODE || node.getAttribute("aria-hidden") === "true") {
        return "";
      }
      return Array.from(node.childNodes).map(shown).join("");
    };
    const labelled = element.getAttribute("aria-label");
    const label = element.labels && element.labels[0] ? element.labels[0].textContent : "";
    return (labelled || label || shown(element) || "").trim();
  });
}

// Presses Tab (Shift+Tab with `backward`) until the focused element's
// name matches `name`, as a keyboard user would get there.
export async function tabTo(page, name, { backward = false, maxPresses = 250 } = {}) {
  for (let press = 0; press < maxPresses; press++) {
    await page.keyboard.press(backward ? "Shift+Tab" : "Tab");
    const focused = await focusedName(page);
    if (typeof name === "string" ? focused === name : name.test(focused)) {
      return;
    }
  }
  throw new Error(`Tab never reached ${name}`);
}

// Sets the rack with the keyboard only.
export async function typeRack(page, rack) {
  await tabTo(page, /^(Rack|Type the rack)$/);
  if ((await focusedName(page)) === "Type the rack") {
    await page.keyboard.press("Enter");
  }
  // The box takes the keyboard once it is drawn.
  await expect(rackInput(page)).toBeFocused();
  await page.keyboard.press("Control+a");
  await page.keyboard.type(rack);
  await expect(rackInput(page)).toHaveValue(rack);
}
