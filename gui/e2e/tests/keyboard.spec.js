// Keyboard-only flows (D18): Tab, Enter, Space and Escape, no pointer.
import { test, expect } from "@playwright/test";
import { openApp, tabTo, typeRack } from "./helpers.js";

test.beforeEach(async ({ page }) => {
  await openApp(page);
});

test("generate, choose and commit a move", async ({ page }) => {
  await typeRack(page, "AEINRST");
  // Enter in the rack generates its moves.
  await page.keyboard.press("Enter");
  const row = page.locator("table.choices tbody tr").filter({ hasText: "8D ANESTRI" }).first();
  await expect(row).toBeVisible();
  await tabTo(page, /8D ANESTRI/);
  // Space selects a play; Enter would commit it.
  await page.keyboard.press("Space");
  await expect(row).toHaveAttribute("aria-selected", "true");
  // Ctrl+Enter records the move selected.
  await page.keyboard.press("Control+Enter");
  await expect(page.locator("footer.status")).toContainText("Turn 2 of 2");

  // Back through the history, whose tab shares the engine's box: a move
  // goes to the position it was played from, with its rack. (Its notes' box
  // is named after it too.)
  await tabTo(page, "History");
  await page.keyboard.press("Enter");
  await tabTo(page, /^8D ANESTRI/);
  await page.keyboard.press("Enter");
  await expect(page.locator("footer.status")).toContainText("Turn 1 of 2");
  await tabTo(page, "End");
  await page.keyboard.press("Enter");
  await expect(page.locator("footer.status")).toContainText("Turn 2 of 2");
});

test("Ctrl+Shift+R draws a random rack", async ({ page }) => {
  await expect(page.getByRole("button", { name: "Draw a random rack" })).toBeEnabled();
  await page.keyboard.press("Control+Shift+R");
  await expect(page.getByRole("group", { name: "Rack tiles" }).locator(".rack-tile")).toHaveCount(7);
});

test("simulate and stop", async ({ page }) => {
  await typeRack(page, "AEINRST");
  // Opening the Sim tab starts a sim.
  await tabTo(page, "Sim");
  await page.keyboard.press("Enter");
  await expect(page.locator(".sim-status")).toContainText("Simulating");
  await tabTo(page, /^Stop/);
  await page.keyboard.press("Enter");
  await expect(page.locator(".sim-status")).toContainText("stopped");
});

test("Enter lists a typed move and Ctrl+Enter commits it", async ({ page }) => {
  await typeRack(page, "AEINRST");
  // The Move box is at the foot of the Moves tab, after the rack.
  await tabTo(page, "Move");
  await page.keyboard.type("8D ANESTRI");
  await page.keyboard.press("Enter");
  const row = page.locator("table.choices tbody tr").filter({ hasText: "8D ANESTRI" }).first();
  await expect(row).toHaveAttribute("aria-selected", "true");
  await expect(page.locator("footer.status")).toContainText("Turn 1 of 1");
  // The play listed takes the keys, so Ctrl+Enter (or Enter) commits it.
  await expect(row).toBeFocused();
  await page.keyboard.press("Control+Enter");
  await expect(page.locator("footer.status")).toContainText("Turn 2 of 2");
});

test("Return tiles takes back an entered play's tiles", async ({ page }) => {
  const tiles = page.getByRole("group", { name: "Rack tiles" }).locator(".rack-tile");
  await typeRack(page, "TSRNIEA");
  await tabTo(page, "Move");
  await page.keyboard.type("8H AT");
  await page.keyboard.press("Enter");
  const row = page.locator("table.choices tbody tr").filter({ hasText: "8H AT" }).first();
  await expect(row).toHaveAttribute("aria-selected", "true");
  // The board shows the play, with its tiles gone from the rack.
  await expect(tiles).toHaveCount(5);
  await page.getByRole("button", { name: /^Return the tiles to the rack/ }).click();
  await expect(tiles).toHaveCount(7);
  await expect(row).not.toHaveAttribute("aria-selected", "true");
  await expect(tiles.locator(".letter")).toHaveText(["A", "E", "I", "N", "R", "S", "T"]);
  // Picked tiles aren't numbered.
  await tiles.nth(0).click();
  await tiles.nth(1).click();
  await expect(page.locator(".rack-tile.held")).toHaveCount(2);
  await expect(page.locator(".rack-tile .pick-order")).toHaveCount(0);
});

test("Enter lists a move the list doesn't have, at its rank", async ({ page }) => {
  // Plays: 15, from its chip under Moves, which opens a field to type in.
  await tabTo(page, /^Plays: /);
  await page.keyboard.press("Enter");
  await expect(page.getByRole("spinbutton", { name: "Plays", exact: true })).toBeFocused();
  await page.keyboard.press("Control+a");
  await page.keyboard.type("15");
  await page.keyboard.press("Enter");
  await expect(page.getByRole("button", { name: "Plays: 15 plays", exact: true })).toBeVisible();
  await typeRack(page, "AEINRST");
  await page.keyboard.press("Enter");
  const rows = page.locator("table.choices tbody tr");
  await expect(rows).toHaveCount(15);
  await tabTo(page, "Move");
  await page.keyboard.type("8H AT");
  await page.keyboard.press("Enter");
  // Listed below the 15, with its rank, and selected; not committed.
  await expect(rows).toHaveCount(16);
  const row = rows.filter({ hasText: "8H AT" }).first();
  await expect(row).toHaveAttribute("aria-selected", "true");
  await expect(row.locator(".rank-cell")).toHaveText(/^\d+$/);
  await expect(page.locator("footer.status")).toContainText("Turn 1 of 1");
});

test("dialogs take focus and close on Escape", async ({ page }) => {
  for (const [menu, name] of [["MAGPIEdx", "New game…"], ["MAGPIEdx", "Lexicons…"], ["Help", "About MAGPIE"]]) {
    await tabTo(page, menu);
    await page.keyboard.press("Enter");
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

test("shortcuts generate and commit the top choice", async ({ page }) => {
  await typeRack(page, "AEINRST");
  await page.keyboard.press("Control+g");
  // Its equal-scoring placements rank by where they put the vowels.
  await expect(page.locator("table.choices tbody tr").first()).toContainText("ANESTRI");
  await page.keyboard.press("Control+t");
  await expect(page.locator("footer.status")).toContainText("Turn 2 of 2");
  await page.keyboard.press("Control+b");
  await expect(page.locator("footer.status")).toContainText("Turn 1 of 2");
  await page.keyboard.press("Control+f");
  await expect(page.locator("footer.status")).toContainText("Turn 2 of 2");
});
