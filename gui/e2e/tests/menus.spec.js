// The top row's menus, and what the Settings window shows and hides.
import { expect, test } from "@playwright/test";
import { openApp, pickMenuItem } from "./helpers.js";

test.beforeEach(async ({ page }) => {
  await openApp(page);
});

// Opens Settings at a section: from the list, or a phone's menu.
async function openSettings(page, section) {
  if (!(await page.getByRole("dialog", { name: "Settings" }).isVisible())) {
    await page.getByRole("button", { name: "Settings", exact: true }).click();
  }
  const menu = page.locator(".settings-section-menu");
  if (await menu.isVisible()) {
    await menu.selectOption({ label: section });
  } else {
    await page.locator(".settings-nav").getByRole("button", { name: section, exact: true }).click();
  }
  await expect(page.locator(".settings-pane h3")).toHaveText(section);
}

test("Search is in the Game menu", async ({ page }) => {
  await pickMenuItem(page, "Game", "Search…");
  await expect(page.getByRole("dialog", { name: "Search" })).toBeVisible();
});

test("the Analyze menu asks whose moves of the game shown", async ({ page }) => {
  await page.getByRole("button", { name: "Analyze", exact: true }).click();
  await page.getByRole("menuitem", { name: "Analyze current game" }).click();
  const choices = page.getByRole("menu", { name: "Analyze current game" }).getByRole("menuitem");
  await expect(choices).toHaveCount(3);
  await expect(choices.first()).toHaveAccessibleName("Both players");
  // A game with no moves has none to analyze.
  await expect(choices.first()).toBeDisabled();
  for (const choice of await choices.all()) {
    await expect(choice).toBeInViewport({ ratio: 1 });
  }
});

test("the advanced settings show with the switch, always, or in a search", async ({ page }) => {
  await openSettings(page, "Simulation");
  const pane = page.locator(".settings-pane");
  await expect(pane.getByText("Time limit:", { exact: true })).toBeVisible();
  await expect(pane.getByText("Cycle the bag:")).toHaveCount(0);
  const advanced = page.getByRole("switch", { name: "Advanced" });
  await advanced.click();
  await expect(pane.getByText("Cycle the bag:")).toBeVisible();
  await advanced.click();
  await expect(pane.getByText("Cycle the bag:")).toHaveCount(0);

  // One with nothing else, in a browser, says why it is empty.
  await openSettings(page, "Lookup tables");
  await expect(pane.getByText("Every setting here is advanced")).toBeVisible();
  // Appearance has none.
  await openSettings(page, "Appearance");
  await expect(pane.getByText("Report width:")).toBeVisible();
  await expect(advanced).toHaveCount(0);
  await openSettings(page, "Simulation");

  await page.getByRole("searchbox", { name: "Search settings" }).fill("cycle the bag");
  await expect(pane.getByText("Cycle the bag:")).toBeVisible();
  await page.getByRole("searchbox", { name: "Search settings" }).fill("");

  await page.getByRole("checkbox", { name: "Always show advanced settings" }).check();
  await expect(pane.getByText("Cycle the bag:")).toBeVisible();
  await expect(advanced).toHaveCount(0);
  await openSettings(page, "RLAMC");
  await expect(pane.getByText("Levels of search:")).toBeVisible();
});

test("the settings name the columns in full", async ({ page }) => {
  await openSettings(page, "Move generation");
  await expect(page.getByRole("checkbox", { name: "Sc (Score)" })).toBeVisible();
  await expect(page.getByRole("checkbox", { name: "Lv (Leave)" })).toBeVisible();
});
