// The top row's menus, and what the Settings window shows and hides.
import { expect, test } from "@playwright/test";
import { expectNoAxeViolations, openApp, pickMenuItem } from "./helpers.js";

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

test("Anagram Search is in the Game menu", async ({ page }) => {
  await pickMenuItem(page, "Game", "Anagram Search…");
  await expect(page.getByRole("dialog", { name: "Anagram Search" })).toBeVisible();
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

test("the advanced settings show with the button, always, or in a search", async ({ page }) => {
  await openSettings(page, "Simulation");
  const pane = page.locator(".settings-pane");
  await expect(pane.getByText("Time limit:", { exact: true })).toBeVisible();
  await expect(pane.getByText("Cycle the bag:")).toHaveCount(0);
  const advanced = page.getByRole("button", { name: /^(Show|Hide) Advanced$/ });
  await expect(advanced).toHaveText("Show Advanced");
  await advanced.click();
  await expect(advanced).toHaveText("Hide Advanced");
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

test("Show Advanced moves neither itself nor the settings above it", async ({ page }) => {
  for (const section of ["Game", "Simulation", "Inference", "Endgame and PEG", "Analysis", "Session", "RLAMC"]) {
    await openSettings(page, section);
    const show = page.getByRole("button", { name: /^(Show|Hide) Advanced$/ });
    await show.scrollIntoViewIfNeeded();
    // Where the button is, and every setting before it.
    const places = () => page.locator(".settings-pane").evaluate((pane) => {
      const button = pane.querySelector(".show-advanced");
      const above = [...pane.querySelectorAll("*")].filter((element) =>
        button.compareDocumentPosition(element) & Node.DOCUMENT_POSITION_PRECEDING);
      const boxes = above.map((element) => element.getBoundingClientRect());
      const { x, y } = button.getBoundingClientRect();
      return [...boxes.map((box) => [box.x, box.y, box.width, box.height]), [x, y]]
        .map((place) => place.map(Math.round).join(" "));
    });
    const before = await places();
    await show.click();
    await expect(page.locator(".settings-advanced .setting-row").first()).toBeAttached();
    expect(await places(), section).toEqual(before);
    await show.click();
    await expect(page.locator(".settings-advanced")).toHaveCount(0);
    expect(await places(), section).toEqual(before);
  }
});

test("the settings name the columns in full", async ({ page }) => {
  await openSettings(page, "Move generation");
  await expect(page.getByRole("checkbox", { name: "Sc (Score)" })).toBeVisible();
  await expect(page.getByRole("checkbox", { name: "Lv (Leave)" })).toBeVisible();
});

// cross-tables' answers, so that the tests don't ask the site itself: every
// search's address goes in the list returned.
async function mockCrossTables(page) {
  const searches = [];
  const headers = { "Access-Control-Allow-Origin": "*", "Cross-Origin-Resource-Policy": "cross-origin" };
  const games = [
    { id: "2", player1name: "Ann Lee", player2name: "Bo Diaz", bingos: "RETAINS", lexicon: "CSW24",
      tourneyname: "Testville", tourneyround: "3", tourneydate: "2026-07-02" },
    { id: "1", player1name: "Cy Park", player2name: "Ann Lee", bingos: null, lexicon: "NWL23",
      tourneyname: "Club Game", tourneyround: "0", tourneydate: null },
  ];
  await page.route("https://api.cross-tables.com/**", async (route) => {
    const url = new URL(route.request().url());
    if (url.pathname === "/players.php") {
      return route.fulfill({ headers, json: { players: [
        { playerid: "7", name: "Ann Lee", location: "Testville", twlrating: "1500", cswrating: "0" },
      ] } });
    }
    if (url.pathname !== "/recentanno.php") {
      return route.fulfill({ headers, json: {} });
    }
    searches.push(url);
    const anno = url.searchParams.get("lexicon") ? games.slice(0, 1) : games;
    return route.fulfill({ headers, json: { anno, overallcount: String(anno.length) } });
  });
  await page.route("https://us-central1-xt-firebase.cloudfunctions.net/**", (route) =>
    route.fulfill({ headers, contentType: "text/plain", body:
      "#character-encoding UTF-8\n#lexicon CSW24\n#player1 Ann Ann\n#player2 Bo Bo\n" +
      ">Ann: AEINRST 8D RETAINS +66 66\n>Bo: AAEIIOU -AAEIIOU +0 0\n" }));
  return searches;
}

test("Find a cross-tables game searches, filters and opens a game", async ({ page }) => {
  const searches = await mockCrossTables(page);
  await pickMenuItem(page, "Game", "Find a cross-tables game…");
  const dialog = page.getByRole("dialog", { name: "Find a cross-tables game" });
  await expect(dialog.getByRole("status").first()).toContainText("2 games");
  await expectNoAxeViolations(page, "Find a cross-tables game");

  // A player picked from the names suggested is looked for by number.
  await dialog.getByRole("combobox", { name: "Player:" }).fill("ann");
  await dialog.getByRole("option", { name: /Ann Lee/ }).click();
  await expect.poll(() => searches.at(-1).searchParams.get("playerid")).toBe("7");
  await dialog.getByRole("combobox", { name: "Lexicon:" }).selectOption("CSW24");
  await expect(dialog.getByRole("status").first()).toContainText("1 game,");

  // Ticking one offers to open or analyze it.
  await dialog.getByRole("checkbox", { name: /Ann Lee/ }).check();
  await expect(dialog.getByRole("button", { name: "Open in new tab" })).toBeInViewport({ ratio: 1 });
  await expect(dialog.getByRole("button", { name: /^Analyze/ })).toBeInViewport({ ratio: 1 });

  await dialog.getByRole("button", { name: /^Ann Lee – Bo Diaz/ }).click();
  await expect(dialog).toHaveCount(0);
  await expect(page.locator("footer.status")).toContainText("of 3");
});

test("the Load box opens a cross-tables game in a browser", async ({ page }) => {
  await mockCrossTables(page);
  const box = page.getByPlaceholder(/^Enter a game ID, URL/);
  await expect(box).toBeInViewport({ ratio: 1 });
  await box.fill("https://www.cross-tables.com/annotated.php?u=2");
  await box.press("Enter");
  await expect(page.locator("footer.status")).toContainText("of 3");
});
