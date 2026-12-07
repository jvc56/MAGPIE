// Keyboard-only flows (D18): Tab, Enter, Space and Escape, no pointer.
import { test, expect } from "@playwright/test";
import { openApp, tabTo, typeRack } from "./helpers.js";

test.beforeEach(async ({ page }) => {
  await openApp(page);
});

test("generate, choose and commit a move", async ({ page }) => {
  await typeRack(page, "AEINRST");
  await tabTo(page, "Generate choices");
  await page.keyboard.press("Enter");
  const row = page.locator("table.choices tbody tr").filter({ hasText: "8D ANESTRI" }).first();
  await expect(row).toBeVisible();
  await tabTo(page, /8D ANESTRI/);
  await page.keyboard.press("Enter");
  await expect(row).toHaveAttribute("aria-selected", "true");
  await tabTo(page, "Commit");
  await page.keyboard.press("Enter");
  await expect(page.locator("footer.status")).toContainText("Turn 2 of 2");

  // Back through the history.
  await tabTo(page, "History");
  await page.keyboard.press("Enter");
  await tabTo(page, /^1/);
  await page.keyboard.press("Enter");
  await expect(page.locator("footer.status")).toContainText("Turn 2 of 2");
  await tabTo(page, "Start", { backward: true });
  await page.keyboard.press("Enter");
  await expect(page.locator("footer.status")).toContainText("Turn 1 of 2");
});

test("simulate and stop", async ({ page }) => {
  await typeRack(page, "AEINRST");
  await tabTo(page, "Simulate");
  await page.keyboard.press("Enter");
  await expect(page.locator(".sim-status")).toContainText("Simulating");
  await tabTo(page, /^Stop/);
  await page.keyboard.press("Enter");
  await expect(page.locator(".sim-status")).toContainText("stopped");
});

test("dialogs take focus and close on Escape", async ({ page }) => {
  for (const name of ["New game…", "Lexicons…", "About"]) {
    await tabTo(page, name);
    await page.keyboard.press("Enter");
    const dialog = page.getByRole("dialog");
    await expect(dialog).toBeVisible();
    expect(await dialog.evaluate((element) => element.contains(document.activeElement))).toBe(true);
    await page.keyboard.press("Tab");
    expect(await dialog.evaluate((element) => element.contains(document.activeElement))).toBe(true);
    await page.keyboard.press("Escape");
    await expect(dialog).toHaveCount(0);
  }
});

test("change a setting", async ({ page }) => {
  await tabTo(page, "Settings");
  await page.keyboard.press("Enter");
  const premium = page.getByLabel(/Label premium squares/);
  await expect(premium).toBeChecked();
  await tabTo(page, /Label premium squares/);
  await page.keyboard.press("Space");
  await expect(premium).not.toBeChecked();
});
