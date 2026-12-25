// Moving panels with the pointer (assets/dock.js, src/layout.rs): the
// History and Engine tabs start in one box; a tab dragged out by its name
// gets a box of its own, which is carried by the grip in its corner, and
// dropped on the middle of the other's box it joins it again. Not on
// phones, which have no grips.
import { test, expect } from "@playwright/test";
import { openApp, typeRack } from "./helpers.js";

const panel = (page, key) => page.locator(`.dock-panel[data-panel="${key}"]`);

const tabs = (page) => page.locator(".dock-panel .panel-header .tab[data-tab]");

// Presses at the middle of `from`, moves in steps to `across` and `down`
// `to` (fractions of its size; its middle), and lets go.
async function drag(page, from, to, across = 0.5, down = 0.5) {
  const start = await from.boundingBox();
  const end = await to.boundingBox();
  const [x0, y0] = [start.x + start.width / 2, start.y + start.height / 2];
  const [x1, y1] = [end.x + end.width * across, end.y + end.height * down];
  await page.mouse.move(x0, y0);
  await page.mouse.down();
  for (let step = 1; step <= 12; step++) {
    await page.mouse.move(x0 + ((x1 - x0) * step) / 12, y0 + ((y1 - y0) * step) / 12);
  }
  await page.mouse.up();
}

// What a press at the middle of `locator` lands on.
async function pressedAt(page, locator) {
  const box = await locator.boundingBox();
  return page.evaluate(([x, y]) => {
    const element = document.elementFromPoint(x, y);
    return element ? element.className || element.tagName : "";
  }, [box.x + box.width / 2, box.y + box.height / 2]);
}

test.beforeEach(async ({ page, isMobile }) => {
  test.skip(isMobile, "phones have no grips");
  await openApp(page);
  // A move in the history, so its table's headings reach the grip.
  await tabs(page).filter({ hasText: "History" }).click();
  if ((await page.locator("table.history thead").count()) === 0) {
    await typeRack(page, "AEINRST");
    await page.keyboard.press("Control+g");
    await expect(page.locator("table.choices tbody tr").first()).toBeVisible();
    await page.keyboard.press("Control+t");
    await tabs(page).filter({ hasText: "History" }).click();
  }
  await expect(page.locator("table.history thead")).toBeVisible();
});

// The History tab dragged to the foot of its box, into one of its own under
// the engine's.
async function splitTabs(page) {
  await drag(page, tabs(page).filter({ hasText: "History" }), panel(page, "history"), 0.5, 0.95);
  await expect(tabs(page)).toHaveCount(0);
  await expect(panel(page, "history")).toBeVisible();
  await expect(panel(page, "engine")).toBeVisible();
}

test("the history and engine share a box at every window size", async ({ page }) => {
  for (const [width, height] of [[1920, 1080], [1280, 720], [960, 1080], [1000, 700]]) {
    await page.setViewportSize({ width, height });
    // Longer than a layout that followed the window took to change.
    await page.waitForTimeout(1000);
    await expect(tabs(page)).toHaveText(["History", "Engine"]);
  }
});

test("the history's grip takes a press over its headings", async ({ page }) => {
  await splitTabs(page);
  const grip = panel(page, "history").locator(".corner-grip");
  expect(await pressedAt(page, grip)).toContain("grip");
});

test("the history dropped on the engine joins its tabs", async ({ page }) => {
  await splitTabs(page);
  await drag(page, panel(page, "history").locator(".corner-grip"), panel(page, "engine"));
  await expect(tabs(page)).toHaveText(["Engine", "History"]);
  await expect(panel(page, "history")).toHaveCount(0);
});

test("the engine dropped on the history joins its tabs", async ({ page }) => {
  await splitTabs(page);
  await drag(page, panel(page, "engine").locator(".corner-grip"), panel(page, "history"));
  await expect(tabs(page)).toHaveText(["History", "Engine"]);
  await expect(panel(page, "engine")).toHaveCount(0);
});
