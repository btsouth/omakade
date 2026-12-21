# Ask ("What now?")

Stuck in a game? Ask tells you what to do next without spoilers. Open the
in-game guide and choose **What now?**, or press X on Xbox/Steam Deck
(Square on PlayStation, Y on Nintendo, X on keyboard). Omakade captures one
resized JPEG frame (up to 1600 px) of the verified game window, sends it with
the game's title, platform when known, recent unlocked achievements, and
playtime to your default Omarchy AI agent, and opens the **Ask** view right
inside the guide card. Locked achievements, personal game notes, and raw window
titles are never sent.

Inside the **Ask** view you can:

- **Ask a follow-up:** Type a follow-up question in the input box and press
  Enter. Follow-ups are text-only (no extra screenshot is taken) and pass the
  last 6 turns of the current game's conversation as untrusted context, keeping
  each agent call stateless and sandboxed.
- **New shot:** Capture a fresh verified screenshot of the game window,
  optionally paired with whatever question you typed in the input box.
- **Look it up (Claude Code):** Ask a follow-up with web search enabled so the
  agent can verify its answer against a guide and name the site it used.
- **Save to Notes:** Explicitly append the latest Ask answer to that game's
  local personal note (`game_notes`) with a date stamp so you can review it in
  Game Details or the guide's **Notes** view later.
- **Clear:** Clear the active conversation thread and delete that game's saved
  rows from the local Ask history.

Ask is **off by default**. Turn it on in **Settings > Controls > In-game Ask**.

## Supported agents and isolation

Ask uses the agent you chose in Omarchy under **Setup > Defaults > Agent**,
signed into your own account and subject to your account's usage limits:

- **Claude Code:** runs `claude -p` with `--tools ""`, `--strict-mcp-config`,
  and `--no-session-persistence` in an isolated empty directory, passing the
  prompt over stdin. **Look it up** enables only `WebSearch` and `WebFetch`.
  Omakade validates the agent's `system/init` tool and MCP server lists and
  fails closed if any unexpected tool or MCP server appears.
- **Codex:** runs `codex exec --ephemeral --json -s read-only -` with the
  prompt passed over stdin and shell, code-mode host, plugins, image viewer,
  sub-agents, skills, MCP servers, apps, browser, and memories disabled.
  Omakade fails closed if the event stream reports any command execution,
  file change, or tool call. Because Codex web search requires code-mode
  host, Codex does not expose **Look it up**.

Both agents run with a scrubbed environment that strips desktop session
sockets (`SSH_AUTH_SOCK`, `DBUS_SESSION_BUS_ADDRESS`,
`HYPRLAND_INSTANCE_SIGNATURE`, `GPG_AGENT_INFO`, `WAYLAND_DISPLAY`).

## Privacy and cleanup

- Screenshots are stored only inside private, owner-only, non-symlink
  `$XDG_RUNTIME_DIR/omakade/ask/shots` (`0700` directory, `0600` JPEG). If
  `$XDG_RUNTIME_DIR` is unavailable or symlinked, Ask refuses to run rather
  than falling back to `/tmp`.
- Screenshots are deleted automatically when an answer completes (immediately
  for Codex; immediately after **Look it up** or after a 5-minute TTL for
  Claude Code), as well as on failure, timeout, policy violation, game change,
  game exit, or daemon startup.
- Completed Q&A exchanges are saved locally in a rolling per-game log (newest
  20 entries per game in `ask_history` inside the owner-only library database)
  so you can pick up where you left off. Clicking **Clear** deletes that game's
  saved rows, turning **Ask** off deletes all saved Ask history, and Replace
  backup restores clear `ask_history`. Ask history is excluded from portable
  backups unless you click **Save to Notes**.
