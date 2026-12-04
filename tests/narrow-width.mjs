// At a phone's width the page is one column that scrolls down, and nothing on
// it passes the view's right edge: the header, the node's card and its buttons,
// the mainnet notice and the settings. Widened again, the network is beside the
// title and the buttons are in a row. Every test file shares one window size,
// so this narrows the view itself. Run with `nix run .#ui-tests`.
import { resolve } from "node:path";

const root = process.env.LOGOS_QT_MCP || new URL("../result-mcp", import.meta.url).pathname;
const { test, run } = await import(resolve(root, "test-framework/framework.mjs"));

// A phone's width, less nothing: the view is the app's whole area.
const PHONE = 360;

// Evaluated in the context of the view's root, so its ids resolve.
async function evalOn(app, expression) {
  const match = ((await app.findByProperty("objectName", "monerodRoot")).matches ?? [])[0];
  if (!match) throw new Error("no monerodRoot");
  const res = await app.inspector.send("evaluate", { objectId: match.id, expression });
  if (res.error) throw new Error(`${expression}: ${res.error}`);
  return res.result;
}

async function waitUntil(app, expression, description, timeout = 10000) {
  await app.waitFor(async () => {
    if (await evalOn(app, expression) !== true) throw new Error(`not yet: ${expression}`);
  }, { timeout, interval: 250, description });
}

// The outermost visible items whose right edge passes the view's.
const PAST_THE_EDGE = `(function () {
  var out = [];
  function walk(it, parentRight) {
    if (!it || !it.visible || it.width <= 0) return;
    var right = it.mapToItem(root, 0, 0).x + it.width;
    if (right > root.width + 1 && parentRight <= root.width + 1) {
      out.push((it.objectName ? it.objectName + " " : "") + String(it).replace(/\\(0x.*$/, "") + " to " + Math.round(right));
      return;
    }
    for (var i = 0; i < it.children.length; i++)
      walk(it.children[i], right);
  }
  walk(root, 0);
  return JSON.stringify(out);
})()`;

// Laid out again after a change, then nothing past the edge.
async function nothingPastTheEdge(app, what) {
  let past = [];
  await app.waitFor(async () => {
    past = JSON.parse(await evalOn(app, PAST_THE_EDGE));
    if (past.length) throw new Error(past.join(", "));
  }, { timeout: 5000, interval: 250, description: `${what} inside the view` });
}

test("narrow width: the view comes up with the node stopped and its settings read", async (app) => {
  await waitUntil(app, "root.ready && root.stopped && root.cfg.rpcBindPort !== undefined",
    "the node's state and settings", 60000);
});

test("narrow width: at a phone's width the page fits, the network under the title", async (app) => {
  await evalOn(app, `root.width = ${PHONE}`);
  await nothingPastTheEdge(app, "the page");
  await waitUntil(app, "header.wrapped", "the network under the title", 5000);
});

// The Tor switch shows only against a monerod_module that reports txProxy.
test("narrow width: on mainnet, its notice and settings fit a phone", async (app) => {
  await evalOn(app, `root.backend.selectNetwork("mainnet")`);
  await waitUntil(app, `root.backend.network === "mainnet" && root.cfg.rpcBindPort === 18081`,
    "mainnet's settings");
  await nothingPastTheEdge(app, "the page on mainnet");
  await evalOn(app, `root.backend.selectNetwork("stagenet")`);
  await waitUntil(app, `root.backend.network === "stagenet"`, "stagenet again");
});

test("narrow width: widened again, the network is beside the title and the buttons in a row", async (app) => {
  await evalOn(app, "root.width = 1100");
  await nothingPastTheEdge(app, "the page");
  await waitUntil(app, "!header.wrapped && !nodeButtons.stacked", "the desktop layout", 5000);
});

run();
