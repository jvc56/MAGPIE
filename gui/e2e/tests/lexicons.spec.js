// The Lexicons view: a word map built in the browser is kept in it.
import { expect, test } from "@playwright/test";
import { openApp, openSettings } from "./helpers.js";

test("a word map built in the browser is there after a reload", async ({ page, isMobile }) => {
  test.skip(isMobile, "word maps are off on a phone");
  await openApp(page);
  await openSettings(page, "Lexicons");
  const row = page.getByRole("listitem").filter({ hasText: "CSW24" });
  await row.getByRole("button", { name: "+ Word map" }).click();
  const ready = page.getByRole("alertdialog");
  await expect(ready).toContainText("The CSW24 word map is ready.", { timeout: 90_000 });
  await ready.getByRole("button", { name: "OK" }).click();
  await expect(row.getByText("✓ Word map")).toBeVisible();

  await openApp(page);
  await openSettings(page, "Lexicons");
  await expect(row.getByText("✓ Word map")).toBeVisible();
});
