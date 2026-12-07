# logos-monerod-ui

`monerod_ui` manages the Monero node that
[`monerod_module`](https://github.com/logos-co/logos-monerod-module) runs in-process: start and stop it, watch it
sync, change its settings, and read its log.

```bash
nix build .#install        # -dev variant, for logos-standalone-app
nix build .#ui-dev         # then: ./result/bin/run-logos-standalone-ui
```

Settings are per network and apply on the next start. The network and the settings form
are locked while the node runs. RPC binds to `127.0.0.1` only, so nothing else on the
network can reach the node. A mainnet node downloads about 60 GB pruned, 250 GB unpruned;
the view warns about it before a mainnet start.

**Tor for payments.** The settings carry a switch for `monerod_module`'s `txProxy`: on
mainnet, on by default, the node sends the payments handed to it to Tor peers only, through the
Tor that comes with Logos. The node always starts with Tor's port set, Tor up or not: while no
Tor peer is connected it holds payments and retries over Tor, and nothing goes out over the
regular network. Switched off, a payment still waiting goes out over the regular network, from
this computer's IP address, after the node next starts; the switch's note says so. On stagenet
and testnet the switch shows off and locked: Monero ships no Tor peers for them. While the node
runs, a **Tor** row shows the port and the node's Tor peers, and, while payments wait, the
module's reason: no Tor peer, Tor not available, or the restart onto the port Tor moved to,
which the node does on its own. **Restart** stops and starts the node; its "i" says when that
helps: Tor peers the node failed to reach are skipped for up to an hour, and a restart lets it
try them again. Against a `monerod_module` that predates `txProxy` the switch and the row
stay hidden, and Save leaves the key out.

The view polls `status()` every 2 s instead of subscribing to `monerodStateChanged`: a UI
plugin's subscription is refused if it is armed before the registry handshake settles, and
a panel built on it silently shows nothing.
The settings shown are the shown network's. They are read on the first poll and after a switch
of network, and again on each poll until a read succeeds; a reply for another network, a read's
or a save's, is dropped; a failed save for another network is logged, not shown. One read is out
at a time, and a read's reply from before a switch of network or a save is dropped too, so a slow
read can't reset the form. Until they arrive the form and Save are disabled.

## Intents

The app **provides** `monero.node.configure` (handoff). A request may carry
`{"network": "stagenet"}`; if the node is stopped the view switches to that network. A
network it doesn't know is a `bad_request`. Until a status call has answered, the backend can't
tell whether the node is stopped, so a request waits for one, 6 s at most. If none has answered by
then, it switches to that network anyway: the first status that answers shows a running node's
own network again. A request still waiting when the app unloads is answered `failed`, as is one that
comes during the unload. The unload waits until `intents_module` has replied to the answer of
every request the backend took, or the call has timed out. Once it is done, a request is refused:
the host may tear the backend down before an answer could go out. Once the app unloads the backend starts nothing new,
not even the start a restart goes on to.

Only the backend answers it, when `intents_module` delivers it (`MonerodBackend::deliver`). The
view doesn't answer on Basecamp's QML path, so an app that asks from its view (`logos.request`)
gets no answer: ask from your backend. CI fails if the view asks or answers an intent itself.
The answer is sent once. If the call fails, or `intents_module` refuses it because it no longer
holds the delivery, the backend logs it and doesn't send it again.

`tests/intents.mjs` asks from another app's backend, `tests/fixtures/node_configure_requester`,
which `nix run .#ui-tests` installs beside this app. `nix flake check`
(`checks.<system>.backend-tests`, `tests/backend`) builds `MonerodBackend` against fakes of the
SDK the builder generates and drives `deliver()`, with `intents_module` taking, failing and
refusing the answer and with requests that come before a status has answered or as the app
unloads, while answers are still out. It also unloads with a restart, a start or a stop still
out, and calls every slot after it, and checks that a failed settings read is asked again, that
one read is out at a time and that a reply from before a switch of network or a save is dropped.

## UI tests

`nix run .#ui-tests` runs `tests/*.mjs` in Basecamp: the backend loads as a core module
(`backend-module.mjs`), `monero.node.configure` goes through `intents_module` (`intents.mjs`),
and at a phone's width nothing on the page passes the view's edge (`narrow-width.mjs`).

## CI

`.github/workflows/ci.yml` builds the package, runs the backend tests (`tests/backend`), checks
that the view neither asks nor answers an intent (`logos.request`, `logos.respond`, `onIntentRequested`), lints `src/qml/Main.qml`,
constructs it (`ci/construct.qml`) and drives the settings form, the `txProxy` states and Restart against a fake
backend (`ci/states.qml`, which prints `STATES-OK`), with Qt from the builder's logos-nix pin. The
QML checks run twice: against the design system Basecamp master ships, and against Basecamp
0.4.0's (b632215), the oldest Basecamp the view supports.

## Doctests

`doctests/run.sh` runs `monerod-ui-app.test.yaml` under `logos-doctest`: it starts a fresh
stagenet node from the UI, waits for **Syncing**, and stops it. It needs outbound P2P to
stagenet peers; the first one has taken anywhere from 10 s to 4 minutes to appear.

`doctests/assert_sync.py` checks what a spec cannot compare: that the height rises, that
the bar stays empty and reads **Waiting for peers** until a peer reports the chain height,
and that `syncLabel` never calls a node **Synchronized** on monerod's word alone — that flag
stays set once a node has synced, so one with no peer left reports it while its chain goes
cold. The card reads **No peers** in the warning colour instead, and appends how far behind
the tip is once `monerod_module` reports a `tipAgeSecs` over 30 block targets — *No peers ·
17 hours behind*. A module that reports no tip age just leaves that off.
Run it against an app started with `QT_QPA_PLATFORM=offscreen QML_INSPECTOR_PORT=3768`.
