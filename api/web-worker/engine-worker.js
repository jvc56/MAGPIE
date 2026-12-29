// MAGPIE Dioxus's web engine (MAGPIE_GUI_PLAN.md §7.2): a module worker that
// relays the JSON protocol of src/impl/engine_dispatch.h, as the desktop
// app's engine process does over stdin and stdout (D24).
//
// The page posts one handshake object first:
//   {magpieEngine: 1, dataBase: "<URL of the data directory>", threads: N}
// then request lines, as strings. The worker posts reply and event lines,
// as strings, and one {"fatal": "<reason>"} line if the engine dies.
//
// The dispatcher reads its data from Emscripten's in-memory file system. The
// worker fills it on demand: the data directory's manifest.json (written by
// gui/scripts/package_web_data.py) lists each lexicon's files, which are
// fetched before the first request naming that lexicon. The lexica request
// is answered from the manifest, since the engine only sees what was fetched.
//
// Requests run one at a time, in order, so a request waiting for its lexicon
// holds back the ones after it.

const PROTOCOL_VERSION = 1;
const POLL_INTERVAL_MS = 100;
const FIRST_POLL_INTERVAL_MS = 5;
const FETCH_TIMEOUT_MS = 30000;
const DATA_ROOT = "data";
// The engine's threads, plus the pool's spare workers for helpers
// (wasmentry/warm-threads.js).
const SPARE_THREADS = 3;
const MAX_THREADS = 32;

let Module;
let engine = 0;
let manifest;
let dataBase;
let threads = 1;
let fatal = false;
let chain = Promise.resolve();
let requestRunning = false;
let soonPoll;
const loadedFiles = new Set();
const lexiconLoads = new Map();
// Lexica whose KWG and KLV2 files were dropped from the file system once the
// game context and the analysis handle both held them (MAGPIE_GUI_PLAN.md
// §5.3): neither reads them again until it loads another lexicon, and the
// bytes would otherwise stay in the wasm heap for the session.
const releasedLexica = new Set();

// Word maps (D3): off unless configure asks for them; built on this device
// by the dispatcher into the file system, kept in IndexedDB with the SHA-256
// of the KWG they came from, and written back to the file system before a
// request names their lexicon. English lexica only (the others' maps are
// 200-500 MB), and only when the wasm memory could grow to 1 GiB.
const WORDMAP_DATABASE = "magpie-gui-wordmaps";
const WORDMAP_MEMORY_MB = 1024;
let wordmaps = false;
let memoryMaximumMB = 0;
const installedWordmaps = new Set();
let wordmapBuilding = null;

function postLine(line) {
  postMessage(line);
}

function failEngine(reason) {
  if (fatal) {
    return;
  }
  fatal = true;
  postLine(JSON.stringify({fatal: String(reason || "The engine stopped.")}));
}

self.addEventListener("error", (event) =>
  failEngine(event.message || "The engine worker failed."));

// The largest shared memory this browser grants, up to limitMB: some phones
// refuse 1 GiB. The module is built to take 2 GiB (Makefile-wasm), which a
// computer gets, since building a big word map after some use of the engine
// takes over 1 GiB.
function sharedMemory(limitMB) {
  for (const maximumMB of [2048, 1024, 512, 256]) {
    if (maximumMB > limitMB) {
      continue;
    }
    try {
      const memory = new WebAssembly.Memory({
        initial: 4096,
        maximum: maximumMB * 16,
        shared: true,
      });
      memoryMaximumMB = maximumMB;
      return memory;
    } catch (error) {
      if (maximumMB === 256) {
        throw error;
      }
    }
  }
  return undefined;
}

function callWithString(fn, text) {
  const argument = Module.stringToNewUTF8(text);
  try {
    return takeString(fn(engine, argument));
  } finally {
    Module._free(argument);
  }
}

function takeString(pointer) {
  if (!pointer) {
    return "";
  }
  try {
    return Module.UTF8ToString(pointer);
  } finally {
    Module._magpie_free_string(pointer);
  }
}

// Each file is requested with its SHA-256 in the URL, when the manifest
// gives it, so a copy of an older file in the browser's HTTP cache is never
// used after the site is redeployed with new data.
function dataUrl(path) {
  const url = new URL(path, dataBase);
  const sha256 = manifest && manifest.sha256 && manifest.sha256[path];
  if (sha256) {
    url.searchParams.set("sha256", sha256);
  }
  return url;
}

async function fetchBytes(path) {
  const response = await fetch(dataUrl(path));
  if (!response.ok) {
    throw new Error(`Could not download ${path} (HTTP ${response.status}).`);
  }
  return new Uint8Array(await response.arrayBuffer());
}

async function loadFiles(paths) {
  const missing = paths.filter((path) => !loadedFiles.has(path));
  const contents = await Promise.all(missing.map(fetchBytes));
  missing.forEach((path, index) => {
    const target = `${DATA_ROOT}/${path}`;
    Module.FS_mkdirTree(target.slice(0, target.lastIndexOf("/")));
    Module.FS_writeFile(target, contents[index]);
    loadedFiles.add(path);
  });
}

function lexiconEntry(name) {
  return manifest.lexica.find((entry) => entry.name === name);
}

// The lexica both engine contexts hold.
function heldLexica() {
  try {
    const reply = JSON.parse(callWithString(
        Module._magpie_engine_request,
        JSON.stringify({id: 0, type: "loadedLexica"})));
    return Array.isArray(reply.lexica) ? reply.lexica : [];
  } catch (error) {
    return [];
  }
}

function largeFiles(entry) {
  return entry.files.filter((path) => path.startsWith("lexica/") &&
                            (path.endsWith(".kwg") || path.endsWith(".klv2")));
}

// Drops the KWG and KLV2 files of every lexicon both contexts hold, but for
// one whose word map is being built from its KWG.
function releaseHeldLexica() {
  for (const name of heldLexica()) {
    const entry = lexiconEntry(name);
    if (!entry || releasedLexica.has(name) || name === wordmapBuilding) {
      continue;
    }
    for (const path of largeFiles(entry)) {
      if (loadedFiles.has(path)) {
        Module.FS_unlink(`${DATA_ROOT}/${path}`);
        loadedFiles.delete(path);
      }
    }
    releasedLexica.add(name);
  }
}

// Fetches a lexicon's files once; a failed download can be retried. A
// lexicon whose large files were dropped is fetched again (usually from the
// HTTP cache) unless both contexts still hold it and the request reads no
// lexicon file itself (`readsFiles`, as a word map build and solveLine do).
function ensureLexicon(name, readsFiles = false) {
  const entry = lexiconEntry(name);
  if (!entry) {
    // The engine reports an unknown lexicon itself.
    return Promise.resolve();
  }
  if (releasedLexica.has(name)) {
    if (!readsFiles && heldLexica().includes(name)) {
      return Promise.resolve();
    }
    releasedLexica.delete(name);
    lexiconLoads.delete(name);
  }
  if (!lexiconLoads.has(name)) {
    const load = loadFiles(entry.files).catch((error) => {
      lexiconLoads.delete(name);
      throw error;
    });
    lexiconLoads.set(name, load);
  }
  return lexiconLoads.get(name);
}

// The frozen files a share-link request reads (src/impl/xs_*.c): a position
// link's word codebook, or a game link's ranking lexicon. Decoding doesn't
// know the link's profile in advance, so it fetches both.
function shareLinkFiles(request) {
  const decoding = String(request.operation).startsWith("decode");
  if (!decoding && request.profile === 0) {
    return [];
  }
  const lexica = decoding ? ["CSW24", "NWL23"]
                          : [request.profile === 2 ? "NWL23" : "CSW24"];
  const extensions = String(request.operation).endsWith("Position")
                         ? ["xsw.json.gz"]
                         : ["kwg", "klv2"];
  return lexica.flatMap((lexicon) => extensions.map(
                            (extension) => `xs/english-v1/${lexicon}.${extension}`));
}

function wordmapSupported(entry) {
  return entry.distribution === "english" && Boolean(entry.kwgSha256) &&
         memoryMaximumMB >= WORDMAP_MEMORY_MB;
}

function wordmapPath(name) {
  return `${DATA_ROOT}/lexica/${name}.wmp`;
}

function openWordmaps() {
  return new Promise((resolve, reject) => {
    const request = indexedDB.open(WORDMAP_DATABASE, 1);
    request.onupgradeneeded = () => {
      request.result.createObjectStore("metadata", {keyPath: "lexicon"});
      request.result.createObjectStore("files");
    };
    request.onerror = () => reject(request.error);
    request.onblocked = () => reject(new Error("Another tab holds the word maps."));
    request.onsuccess = () => resolve(request.result);
  });
}

// Runs `perform` in one transaction over both stores and resolves with what
// it returns once the transaction completes. Storage may be unavailable
// (private windows), which callers treat as having no saved maps.
async function wordmapTransaction(mode, perform) {
  const db = await openWordmaps();
  try {
    return await new Promise((resolve, reject) => {
      const tx = db.transaction(["metadata", "files"], mode);
      const result = {};
      perform(tx, result);
      tx.oncomplete = () => resolve(result.value);
      tx.onabort = () => reject(tx.error || new Error("The word map store failed."));
    });
  } finally {
    db.close();
  }
}

// The lexica with a saved word map from the KWG this site serves.
async function savedWordmaps() {
  try {
    const records = await wordmapTransaction("readonly", (tx, result) => {
      const request = tx.objectStore("metadata").getAll();
      request.onsuccess = () => { result.value = request.result; };
    });
    return new Set((records || [])
                       .filter((record) => lexiconEntry(record.lexicon)?.kwgSha256 ===
                                           record.kwgSha256)
                       .map((record) => record.lexicon));
  } catch (error) {
    return new Set();
  }
}

async function saveWordmap(entry, bytes) {
  // The file goes in before its record: a put that throws leaves no record
  // of a map that isn't there.
  const save = (file) => wordmapTransaction("readwrite", (tx) => {
    tx.objectStore("files").put(file, entry.name);
    tx.objectStore("metadata").put(
        {lexicon: entry.name, kwgSha256: entry.kwgSha256, bytes: bytes.byteLength});
  });
  try {
    await save(new Blob([bytes]));
  } catch (error) {
    // Safari stores no Blob in a private window, and Chrome no plain bytes
    // as large as a word map.
    await save(bytes);
  }
}

async function readWordmap(entry) {
  const record = await wordmapTransaction("readonly", (tx, result) => {
    const metadata = tx.objectStore("metadata").get(entry.name);
    const file = tx.objectStore("files").get(entry.name);
    file.onsuccess = () => {
      result.value = {metadata: metadata.result, file: file.result};
    };
  });
  if (!record?.file || record.metadata?.kwgSha256 !== entry.kwgSha256) {
    return null;
  }
  return record.file instanceof Blob ? new Uint8Array(await record.file.arrayBuffer())
                                     : record.file;
}

// Puts the lexicon's saved word map where -wmp auto finds it.
async function installWordmap(name) {
  const entry = lexiconEntry(name);
  if (!wordmaps || !entry || !wordmapSupported(entry) ||
      installedWordmaps.has(name)) {
    return;
  }
  try {
    const bytes = await readWordmap(entry);
    if (bytes) {
      Module.FS_mkdirTree(`${DATA_ROOT}/lexica`);
      Module.FS_writeFile(wordmapPath(name), bytes);
      installedWordmaps.add(name);
    }
  } catch (error) {
    console.warn(`Could not load the ${name} word map: ${error.message}`);
  }
}

function removeInstalledWordmaps() {
  for (const name of installedWordmaps) {
    try {
      Module.FS_unlink(wordmapPath(name));
    } catch (error) {
      // Already gone.
    }
  }
  installedWordmaps.clear();
}

// After a word map build finishes, keeps the map in IndexedDB. A failure to
// save loses nothing but the next visit's map.
async function keepBuiltWordmap(reply) {
  const status = JSON.parse(reply);
  if (!wordmapBuilding || status.lexicon !== wordmapBuilding || !status.finished) {
    return;
  }
  wordmapBuilding = null;
  if (status.buildError) {
    return;
  }
  const entry = lexiconEntry(status.lexicon);
  installedWordmaps.add(status.lexicon);
  try {
    await saveWordmap(entry, Module.FS_readFile(wordmapPath(status.lexicon)));
  } catch (error) {
    console.warn(`Could not keep the ${status.lexicon} word map: ${error.message}`);
  }
}

// The MAGPIE-DATA release manifest the site's data came from, which the app
// reads for which editions are current: the site serves its own copy, as
// it serves the data, whatever URL the request names.
let manifestFetch = null;

function fetchReleaseManifest() {
  manifestFetch = {finished: false};
  const fetching = manifestFetch;
  fetch(new URL("release-manifest.json", dataBase), {cache: "no-cache"})
    .then((response) => {
      if (!response.ok) {
        throw new Error(`HTTP ${response.status}`);
      }
      return response.json();
    })
    .then((released) => {
      fetching.manifest = released;
    })
    .catch((error) => {
      fetching.fetchError = `Could not read the data manifest: ${error.message}`;
    })
    .finally(() => {
      fetching.finished = true;
    });
}

async function lexicaReply(id) {
  const saved = await savedWordmaps();
  return JSON.stringify({
    id,
    lexica: manifest.lexica.map((entry) => ({
      name: entry.name,
      distribution: entry.distribution,
      hasWordmap: wordmapSupported(entry) &&
                  (saved.has(entry.name) || installedWordmaps.has(entry.name)),
      wordmapSupported: wordmapSupported(entry),
    })),
  });
}

// A game's GCG for the Load box, from where the command line's `load`
// takes one (get_gcg.c): a cross-tables game's id or link, a woogles.io
// game's id or link, or any other URL of a GCG file. The engine downloads
// them on desktop; in a browser it can't, so the worker does, as far as each
// site lets a page on another site read it.
async function fetchGcg(source) {
  const text = source.trim();
  const crossTables = text.match(/cross-tables\.com\/annotated\.php\?u=(\d+)/);
  const crossTablesId = crossTables ? crossTables[1] : (/^\d+$/.test(text) ? text : null);
  if (crossTablesId) {
    // cross-tables' own GCG function, which its pages use, lets other
    // sites' pages read it.
    return fetchText(
        `https://us-central1-xt-firebase.cloudfunctions.net/annotatedGcg?id=${crossTablesId}`,
        {}, `cross-tables game ${crossTablesId}`);
  }
  const woogles = text.match(/woogles\.io\/game\/([A-Za-z0-9]+)/);
  const wooglesId = woogles ? woogles[1] : (/^[A-Za-z0-9]+$/.test(text) ? text : null);
  if (wooglesId) {
    return fetchWooglesGcg(wooglesId);
  }
  if (/^https?:\/\//i.test(text)) {
    return fetchText(text, {}, text);
  }
  throw new Error(
      "That isn't a cross-tables or woogles.io game's id or link, or a GCG file's URL. " +
      "In a browser, open a GCG on your computer with Game ▸ Open GCG….");
}

// A woogles.io game's GCG. Woogles lets no other site's page read its API (it
// has no CORS headers), so this asks for it at the site the app is on, which
// forwards the call to Woogles where it is set up to (magpiedx.birdtest.org:
// birdtest's infra/magpiedx).
async function fetchWooglesGcg(gameId) {
  const what = `woogles.io game ${gameId}`;
  const response = await fetchReply(
      new URL("/api/game_service.GameMetadataService/GetGCG", self.location.origin),
      {method: "POST", headers: {"Content-Type": "application/json"},
       body: JSON.stringify({game_id: gameId})},
      what);
  let reply = null;
  try {
    reply = JSON.parse(await response.text());
  } catch (ignored) {
    // The site's own page or error, not Woogles' answer.
  }
  if (reply !== null && typeof reply.gcg === "string") {
    return reply.gcg;
  }
  // Woogles answers a game it doesn't have with a code and a message.
  if (reply !== null && typeof reply.code === "string") {
    throw new Error(`Couldn't download ${what}: Woogles has no such game, or it isn't over.`);
  }
  if (response.status >= 500) {
    throw new Error(`Couldn't download ${what}: the site answered ${response.status}.`);
  }
  throw new Error(
      `Couldn't download ${what}: Woogles doesn't let other sites' pages read ` +
      "its games. Download the game's GCG from Woogles and open it here, or " +
      "use the desktop app.");
}

// A download's text, or an error that says what couldn't be downloaded.
async function fetchText(url, options, what) {
  const response = await fetchReply(url, options, what);
  if (!response.ok) {
    throw new Error(`Couldn't download ${what}: the site answered ${response.status}.`);
  }
  return response.text();
}

// The answer at `url`, whatever its status, or an error if there is none.
async function fetchReply(url, options, what) {
  try {
    // A server that never answers would hold up every later request.
    return await fetch(url, {...options, signal: AbortSignal.timeout(FETCH_TIMEOUT_MS)});
  } catch (error) {
    if (error.name === "TimeoutError") {
      throw new Error(`Couldn't download ${what}: the site didn't answer.`);
    }
    throw new Error(
        `Couldn't download ${what}: the site may not let a browser page read it. ` +
        "Download the file and open it with Game ▸ Open GCG…, or use the desktop app.");
  }
}

async function handle(line) {
  if (fatal) {
    return;
  }
  let request;
  try {
    request = JSON.parse(line);
  } catch (error) {
    postLine(JSON.stringify({error: "The request is not JSON."}));
    return;
  }
  const id = request.id;
  try {
    if (request.type === "lexica") {
      postLine(await lexicaReply(id));
      return;
    }
    if (request.type === "fetchGcg") {
      try {
        postLine(JSON.stringify({id, gcg: await fetchGcg(String(request.source || ""))}));
      } catch (error) {
        postLine(JSON.stringify({id, error: error.message}));
      }
      return;
    }
    if (request.type === "fetchManifest") {
      fetchReleaseManifest();
      postLine(JSON.stringify({id, started: true}));
      return;
    }
    if (request.type === "manifestStatus") {
      postLine(JSON.stringify({id, ...(manifestFetch || {})}));
      return;
    }
    if (request.type === "buildWordmap" &&
        !wordmapSupported(lexiconEntry(request.lexicon) || {})) {
      postLine(JSON.stringify(
          {id, error: "This browser builds word maps for English lexica only."}));
      return;
    }
    if (typeof request.lexicon === "string" && request.lexicon) {
      // A word map build reads the KWG, and solveLine loads the lexicon on
      // an engine handle of its own, so both need its files present.
      await ensureLexicon(request.lexicon, request.type === "buildWordmap" ||
                                               request.type === "solveLine");
      if (request.type !== "buildWordmap") {
        await installWordmap(request.lexicon);
      }
    }
    if (request.type === "configure" && typeof request.wmp === "string") {
      wordmaps = request.wmp !== "false";
      if (!wordmaps) {
        removeInstalledWordmaps();
      }
    }
    if (request.type === "xs") {
      await loadFiles(shareLinkFiles(request));
      // The ranker names its lexicon as lexica/../xs/english-v1/<name>, so
      // the lexica folder must exist even before any lexicon is fetched.
      Module.FS_mkdirTree(`${DATA_ROOT}/lexica`);
    }
    if (request.type === "configure" && Number.isInteger(request.threads)) {
      threads = Math.max(1, Math.min(MAX_THREADS, request.threads));
    }
    if (request.type === "analyze" || request.type === "buildWordmap") {
      // Pthreads start from this thread's event loop, so the pool must hold
      // every worker the analysis will ask for before it starts.
      await Module.warmThreads(threads + SPARE_THREADS);
    }
    if (fatal) {
      return;
    }
    requestRunning = true;
    let reply;
    try {
      reply = callWithString(Module._magpie_engine_request, line);
      postLine(reply);
      if (request.type === "buildWordmap" && !JSON.parse(reply).error) {
        wordmapBuilding = request.lexicon;
      }
      if (typeof request.lexicon === "string" && request.lexicon) {
        releaseHeldLexica();
      }
    } finally {
      requestRunning = false;
      pollSoon();
    }
    if (request.type === "wordmapStatus") {
      // Requests after this one wait for the save, so a lexica request the
      // finished build prompts sees the saved map.
      await keepBuiltWordmap(reply);
    }
  } catch (error) {
    if (fatal || error instanceof WebAssembly.RuntimeError) {
      failEngine(error.message);
    } else {
      postLine(JSON.stringify({id, error: error.message}));
    }
  }
}

function poll() {
  if (fatal || !engine || requestRunning) {
    return;
  }
  try {
    const events = JSON.parse(takeString(Module._magpie_engine_poll(engine)));
    for (const event of events) {
      postLine(JSON.stringify(event));
    }
    if (events.length > 0) {
      pollSoon();
    }
  } catch (error) {
    failEngine(error.message);
  }
}

// Polls again FIRST_POLL_INTERVAL_MS from now, then at doubling intervals
// until the regular ones take over, as the desktop's relay does: an analysis
// that takes milliseconds, as MAGPIE's decision to challenge a play does, is
// then reported in about as many.
function pollSoon(interval = FIRST_POLL_INTERVAL_MS) {
  clearTimeout(soonPoll);
  if (interval >= POLL_INTERVAL_MS) {
    return;
  }
  soonPoll = setTimeout(() => {
    pollSoon(2 * interval);
    poll();
  }, interval);
}

async function start(handshake) {
  if (handshake.magpieEngine !== PROTOCOL_VERSION) {
    throw new Error(
      `The app speaks protocol ${handshake.magpieEngine}, this engine ` +
        `${PROTOCOL_VERSION}.`);
  }
  if (typeof SharedArrayBuffer === "undefined") {
    throw new Error(
      "The engine needs a cross-origin isolated page (HTTPS with COOP and " +
        "COEP headers).");
  }
  dataBase = new URL(handshake.dataBase, import.meta.url);
  threads = Math.max(1, Math.min(MAX_THREADS, handshake.threads || 1));
  const {default: createMagpieEngine} = await import(
    "./magpie_gui_worker.js");
  Module = await createMagpieEngine({
    initialThreadPoolSize: threads + SPARE_THREADS,
    wasmMemory: sharedMemory(handshake.memoryMB || 1024),
    onAbort: failEngine,
    print: (text) => console.log(text),
    printErr: (text) => console.warn(text),
    // import.meta.url, not self.location: a worker can be given a blob: address.
    locateFile: (path) => new URL(path, import.meta.url).href,
  });
  // Revalidated, since it names the files of the data deployed now.
  const response = await fetch(new URL("manifest.json", dataBase), {cache: "no-cache"});
  if (!response.ok) {
    throw new Error(
      `Could not download the data manifest (HTTP ${response.status}).`);
  }
  manifest = await response.json();
  await loadFiles(manifest.common);
  const root = Module.stringToNewUTF8(DATA_ROOT);
  try {
    engine = Module._magpie_engine_create(root);
  } finally {
    Module._free(root);
  }
  setInterval(poll, POLL_INTERVAL_MS);
}

onmessage = ({data}) => {
  if (fatal) {
    return;
  }
  if (typeof data === "string") {
    chain = chain.then(() => handle(data));
    return;
  }
  if (data && typeof data === "object" && "magpieEngine" in data) {
    chain = chain.then(() => start(data)).catch((error) =>
      failEngine(error.message));
  }
};

// Listening now: the page posts nothing before this (Chrome can drop what
// a module worker is sent while it loads).
postLine(JSON.stringify({ready: 1}));
