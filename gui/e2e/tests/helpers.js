import { expect } from "@playwright/test";
import AxeBuilder from "@axe-core/playwright";

// Opens the app and waits for the engine's first game.
export async function openApp(page) {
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

export async function setRack(page, rack) {
  await page.getByRole("button", { name: "Set rack" }).click();
  await page.getByPlaceholder("AEINRST or ?").fill(rack);
  await page.getByRole("button", { name: "Set", exact: true }).click();
}

// The focused element's accessible name, roughly: its label or its text.
function focusedName(page) {
  return page.evaluate(() => {
    const element = document.activeElement;
    if (!element || element === document.body) {
      return "";
    }
    const labelled = element.getAttribute("aria-label");
    const label = element.labels && element.labels[0] ? element.labels[0].textContent : "";
    return (labelled || label || element.textContent || "").trim();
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
  await tabTo(page, "Set rack");
  await page.keyboard.press("Enter");
  await expect(page.getByPlaceholder("AEINRST or ?")).toBeFocused();
  await page.keyboard.type(rack);
  await page.keyboard.press("Enter");
  await expect(page.getByPlaceholder("AEINRST or ?")).toHaveCount(0);
}
