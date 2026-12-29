// axe-core on each view (D18, MAGPIE_GUI_PLAN.md §8).
import { test, expect } from "@playwright/test";
import { openApp, expectNoAxeViolations, pickMenuItem, setRack } from "./helpers.js";

test.beforeEach(async ({ page }) => {
  await openApp(page);
});

test("the board and its panels", async ({ page }) => {
  await expectNoAxeViolations(page, "the start");
  // The Moves tab generates once the rack is in.
  await setRack(page, "AEINRST");
  await expect(page.getByText("8D ANESTRI").first()).toBeVisible();
  await expectNoAxeViolations(page, "generated choices");
  // The PEG tab is offered only near the end of a game, and the history
  // is a panel of its own, already checked.
  for (const tab of ["Sim", "Infer", "Threats"]) {
    await page.getByRole("tab", { name: tab }).first().click();
    await expectNoAxeViolations(page, `the ${tab} tab`);
  }
});

test("the settings", async ({ page }) => {
  await page.getByRole("button", { name: "Settings", exact: true }).click();
  await expect(page.getByRole("dialog", { name: "Settings" })).toBeVisible();
  await expectNoAxeViolations(page, "the settings");
  // The sections which were windows of their own.
  for (const section of ["Zen mode", "Lexicons", "Board layouts", "Reset"]) {
    // A phone has a menu of the sections in the list's place.
    const menu = page.locator(".settings-section-menu");
    if (await menu.isVisible()) {
      await menu.selectOption({ label: section });
    } else {
      await page.locator(".settings-nav").getByRole("button", { name: section, exact: true }).click();
    }
    await expectNoAxeViolations(page, `Settings ▸ ${section}`);
  }
});

test("the menus", async ({ page }) => {
  for (const menu of ["Game", "Analyze", "Help"]) {
    await page.getByRole("button", { name: menu, exact: true }).click();
    await expect(page.getByRole("menu")).toBeVisible();
    await expectNoAxeViolations(page, `the ${menu} menu`);
    await page.keyboard.press("Escape");
    await expect(page.getByRole("menu")).toHaveCount(0);
  }
});

test("a sim", async ({ page }) => {
  await setRack(page, "AEINRST");
  // The Sim tab starts a sim when it opens.
  await page.getByRole("tab", { name: "Sim" }).click();
  await expect(page.locator(".sim-status")).toBeVisible();
  await expectNoAxeViolations(page, "a running sim");
  await page.getByRole("button", { name: /Stop/ }).first().click();
  await expect(page.locator(".sim-status")).toContainText("stopped");
  await expectNoAxeViolations(page, "a stopped sim");
});

for (const [menu, name] of [
  ["Game", "New game…"], ["Game", "Open GCG…"], ["Game", "Share…"],
  ["Help", "Keyboard shortcuts"], ["Help", "About MAGPIE"],
]) {
  test(`the ${name.replace("…", "")} dialog`, async ({ page }) => {
    await pickMenuItem(page, menu, name);
    await expect(page.getByRole("dialog")).toBeVisible();
    await expectNoAxeViolations(page, `the ${name} dialog`);
  });
}

test("the light theme", async ({ page }) => {
  await page.getByRole("button", { name: "Settings", exact: true }).click();
  await page.getByLabel("Theme").selectOption({ label: "Light" });
  await page.keyboard.press("Escape");
  await setRack(page, "AEINRST");
  await expect(page.getByText("8D ANESTRI").first()).toBeVisible();
  await expectNoAxeViolations(page, "the light theme");
});
