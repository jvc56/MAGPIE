// The page's own wheel scrolling (assets/wheel.js), which the Linux desktop
// app loads so that a fast scroll stops with the wheel rather than crawling
// on (WebKitGTK animated each turn, and fast turns piled up). It needs no
// built app: a page of its own, with a long list in a box as the Moves
// table is.
import { test, expect } from "@playwright/test";
import { readFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";

const gui = join(dirname(fileURLToPath(import.meta.url)), "..", "..");
const script = join(gui, "assets", "wheel.js");

const PAGE = `<!DOCTYPE html>
<html><body style="margin:0">
  <div id="outer" style="height:400px; overflow:auto">
    <div style="height:100px">above</div>
    <div id="list" style="height:300px; overflow:auto">
      ${Array.from({ length: 300 }, (_, row) => `<div style="height:24px">row ${row}</div>`).join("")}
    </div>
    <div style="height:600px">below</div>
  </div>
</body></html>`;

// Two frames, so a frame's waiting turns are applied.
const frames = (page) =>
  page.evaluate(() => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done))));

// A phone has no wheel, and Playwright's mobile WebKit sends none.
test.skip(({ browserName, isMobile }) => browserName === "webkit" && isMobile,
  "no mouse wheel in mobile WebKit");

test.beforeEach(async ({ page }) => {
  await page.setContent(PAGE);
  await page.addScriptTag({ path: script });
});

test("a fast scroll stops with the wheel", async ({ page }) => {
  const list = page.locator("#list");
  await list.hover();
  for (let turn = 0; turn < 30; turn++) {
    await page.mouse.wheel(0, 120);
  }
  await frames(page);
  const landed = await list.evaluate((box) => box.scrollTop);
  expect(landed).toBeGreaterThan(30 * 120 * 0.9);
  // Nothing goes on scrolling after the wheel stops.
  await page.waitForTimeout(600);
  expect(await list.evaluate((box) => box.scrollTop)).toBe(landed);
});

test("at its end a box passes the wheel to the one around it", async ({ page }) => {
  const list = page.locator("#list");
  await list.hover();
  const end = await list.evaluate((box) => box.scrollHeight - box.clientHeight);
  for (let turn = 0; turn < 80; turn++) {
    await page.mouse.wheel(0, 120);
  }
  await frames(page);
  expect(await list.evaluate((box) => box.scrollTop)).toBeGreaterThanOrEqual(end - 1);
  expect(await page.locator("#outer").evaluate((box) => box.scrollTop)).toBeGreaterThan(0);
});

test("the desktop app loads it on Linux", () => {
  const desktop = readFileSync(join(gui, "src", "platform", "desktop.rs"), "utf8");
  expect(desktop).toContain('include_str!("../../assets/wheel.js")');
  expect(desktop).toMatch(/document::eval\(WHEEL_SCRIPT\)/);
});
