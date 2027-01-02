// The built web app (gui/README.md: worker, data, `dx build --platform web`)
// under Playwright: Chromium and WebKit at desktop size, and phone profiles
// for both budget tiers (MAGPIE_GUI_PLAN.md §8). MAGPIE_GUI_WEB_DIR serves
// another build; MAGPIE_GUI_BROWSERS limits the browsers (e.g. "chromium").
import { defineConfig, devices } from "@playwright/test";

const port = Number(process.env.MAGPIE_GUI_TEST_PORT || 8767);
const browsers = (process.env.MAGPIE_GUI_BROWSERS || "chromium,webkit").split(",");

// Playwright has no Galaxy S21: 360x800 at 3x, a touch phone.
const galaxyS21 = {
  viewport: { width: 360, height: 800 },
  deviceScaleFactor: 3,
  isMobile: true,
  hasTouch: true,
  userAgent:
    "Mozilla/5.0 (Linux; Android 14; SM-G991B) AppleWebKit/537.36 (KHTML, like Gecko) " +
    "Chrome/131.0.0.0 Mobile Safari/537.36",
};

// MAGPIE_GUI_CHROMIUM runs a Chromium already on the machine instead of
// the one this Playwright version installs.
const chromium = process.env.MAGPIE_GUI_CHROMIUM
  ? { launchOptions: { executablePath: process.env.MAGPIE_GUI_CHROMIUM } }
  : {};

const projects = [
  { name: "chromium", use: { ...devices["Desktop Chrome"], ...chromium } },
  { name: "galaxy-s21", use: { ...devices["Desktop Chrome"], ...galaxyS21, ...chromium } },
  // Linux WebKit's wasm sometimes fails at startup with an out-of-bounds
  // memory access in a wasm-bindgen closure (about one start in three on
  // Playwright's Ubuntu 20.04 build; never in Chromium). Retried once until
  // that is understood, as wasmentry/ retries its WebKit startup stalls.
  { name: "webkit", retries: 1, use: { ...devices["Desktop Safari"] } },
  { name: "iphone", retries: 1, use: { ...devices["iPhone 15"] } },
].filter((project) => browsers.includes(
  project.name === "galaxy-s21" ? "chromium" : project.name === "iphone" ? "webkit" : project.name));

export default defineConfig({
  testDir: "./tests",
  // Each test starts an engine of its own, with a thread per core, in a
  // browser of its own, and they share nothing but the files served. Two at
  // once keep CI's four cores busy; one at a time elsewhere.
  fullyParallel: true,
  workers: process.env.CI ? 2 : 1,
  retries: 0,
  forbidOnly: !!process.env.CI,
  // In CI, a run that has failed this often stops: tests failing one after
  // another, each up to its timeout, would otherwise hold the job for hours.
  maxFailures: process.env.CI ? 8 : 0,
  timeout: 120_000,
  reporter: process.env.CI ? [["line"], ["html", { open: "never" }]] : "list",
  use: {
    baseURL: `http://127.0.0.1:${port}/`,
    trace: "retain-on-failure",
    screenshot: "only-on-failure",
  },
  projects,
  webServer: {
    command: `python3 -u serve.py --port ${port}` +
             (process.env.MAGPIE_GUI_WEB_DIR ? ` --directory ${process.env.MAGPIE_GUI_WEB_DIR}` : ""),
    url: `http://127.0.0.1:${port}/`,
    reuseExistingServer: !process.env.CI,
  },
});
