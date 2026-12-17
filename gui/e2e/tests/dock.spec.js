// Moving panels with the pointer (assets/dock.js, src/layout.rs): a box
// of one tab (History or Engine alone) is carried by the grip in its
// corner, and dropped on the middle of the other's box it joins it, the
// two shown as tabs. Not on phones, which have no grips.
import { test, expect } from "@playwright/test";
import { openApp, typeRack } from "./helpers.js";

const panel = (page, key) => page.locator(`.dock-panel[data-panel="${key}"]`);

// Presses at the middle of `from`, moves in steps to the middle of `to`,
// and lets go.
async function drag(page, from, to) {
  const start = await from.boundingBox();
  const end = await to.boundingBox();
  const [x0, y0] = [start.x + start.width / 2, start.y + start.height / 2];
  const [x1, y1] = [end.x + end.width / 2, end.y + end.height / 2];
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
  if ((await page.locator("table.history thead").count()) === 0) {
    await typeRack(page, "AEINRST");
    await page.keyboard.press("Control+g");
    await expect(page.locator("table.choices tbody tr").first()).toBeVisible();
    await page.keyboard.press("Control+t");
  }
  await expect(page.locator("table.history thead")).toBeVisible();
});

test("the history's grip takes a press over its headings", async ({ page }) => {
  const grip = panel(page, "history").locator(".corner-grip");
  expect(await pressedAt(page, grip)).toContain("grip");
});

test("the history dropped on the engine joins its tabs", async ({ page }) => {
  await drag(page, panel(page, "history").locator(".corner-grip"), panel(page, "engine"));
  const tabs = page.locator(".dock-panel .panel-header .tab[data-tab]");
  await expect(tabs).toHaveText(["Engine", "History"]);
  await expect(panel(page, "history")).toHaveCount(0);
});

test("the engine dropped on the history joins its tabs", async ({ page }) => {
  await drag(page, panel(page, "engine").locator(".corner-grip"), panel(page, "history"));
  const tabs = page.locator(".dock-panel .panel-header .tab[data-tab]");
  await expect(tabs).toHaveText(["History", "Engine"]);
  await expect(panel(page, "engine")).toHaveCount(0);
});
