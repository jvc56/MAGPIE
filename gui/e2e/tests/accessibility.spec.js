// axe-core on each view (D18, MAGPIE_GUI_PLAN.md §8).
import { test, expect } from "@playwright/test";
import { openApp, expectNoAxeViolations, setRack } from "./helpers.js";

test.beforeEach(async ({ page }) => {
  await openApp(page);
});

test("the board and its panels", async ({ page }) => {
  await expectNoAxeViolations(page, "the start");
  await setRack(page, "AEINRST");
  await page.getByRole("button", { name: "Generate choices" }).click();
  await expect(page.getByText("8D ANESTRI").first()).toBeVisible();
  await expectNoAxeViolations(page, "generated choices");
  await page.getByRole("tab", { name: "History" }).click();
  await expectNoAxeViolations(page, "the history tab");
  await page.getByRole("tab", { name: "Settings" }).click();
  await expectNoAxeViolations(page, "the settings tab");
});

test("a sim", async ({ page }) => {
  await setRack(page, "AEINRST");
  await page.getByRole("button", { name: "Simulate" }).click();
  await expect(page.locator(".sim-status")).toBeVisible();
  await expectNoAxeViolations(page, "a running sim");
  await page.getByRole("button", { name: /Stop/ }).first().click();
  await expect(page.locator(".sim-status")).toContainText("stopped");
  await expectNoAxeViolations(page, "a stopped sim");
});

for (const name of ["New game…", "Open GCG…", "Export GCG…", "Share…", "Lexicons…", "About"]) {
  test(`the ${name.replace("…", "")} dialog`, async ({ page }) => {
    await page.getByRole("button", { name, exact: true }).click();
    await expect(page.getByRole("dialog")).toBeVisible();
    await expectNoAxeViolations(page, `the ${name} dialog`);
  });
}

test("editing a position", async ({ page }) => {
  await page.getByRole("button", { name: "Edit position" }).click();
  await expectNoAxeViolations(page, "edit position");
});

test("the light theme", async ({ page }) => {
  await page.getByRole("tab", { name: "Settings" }).click();
  await page.getByLabel("Theme").selectOption({ label: "Light" });
  await setRack(page, "AEINRST");
  await page.getByRole("button", { name: "Generate choices" }).click();
  await expect(page.getByText("8D ANESTRI").first()).toBeVisible();
  await expectNoAxeViolations(page, "the light theme");
  await page.getByRole("tab", { name: "Settings" }).click();
  await expectNoAxeViolations(page, "the light theme's settings");
});
