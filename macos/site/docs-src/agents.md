---
title: Coding Agents
description: Give Claude Code, Codex, opencode, and Pi native control over Shoe splits, background servers, test runs, and status notifications.
section: Automate
order: 2
---

Shoe is designed for workflows where AI coding agents run alongside you in the terminal, spawning dev servers in splits, running long test suites, reading logs, and notifying you only when they are blocked or finished.

## One-click setup on macOS

Choose **Shoe › Set Up Shoe for Agents…** from the menu bar (or Command Palette <kbd>⇧⌘P</kbd>).

Shoe automatically detects installed agents on your Mac and writes a lightweight `shoe/SKILL.md` skill that teaches them how to use `shoe @`:

| Agent | Detection folder | Skill location |
| --- | --- | --- |
| **Claude Code** | `~/.claude` (or `$CLAUDE_CONFIG_DIR`) | `~/.claude/skills/shoe/SKILL.md` |
| **Codex** | `~/.codex` (or `$CODEX_HOME`) | `~/.agents/skills/shoe/SKILL.md` |
| **opencode** | `~/.config/opencode` | `~/.agents/skills/shoe/SKILL.md` |
| **Pi** | `~/.pi` | `~/.agents/skills/shoe/SKILL.md` |

> [!NOTE]
> Shoe never overwrites a custom `shoe/SKILL.md` you created yourself; it only updates files carrying its own marker comment.

## Setup on remote Linux servers

If you run coding agents inside an [SSH Remote](ssh.md) Shoe window, install the skill directly on that server with:

```sh
shoe @ skill --install
```

You can also inspect the exact guide that agents read at any time:

```sh
shoe @ skill
```

## What agents can do in Shoe

Once installed, an agent running inside Shoe automatically verifies its environment with `shoe @ ls --self` and can:

1. **Run builds and tests in dedicated splits:**
   ```sh
   id=$(shoe @ launch --wait --hold --type=split --title=tests make test)
   shoe @ get-text --id="$id" --scrollback
   shoe @ close --force --id="$id"
   ```
2. **Start long-running dev servers and inspect their output:**
   ```sh
   id=$(shoe @ launch --type=split --direction=down --title=server npm run dev)
   shoe @ get-text --id="$id"
   ```
3. **Report progress and blocked states without interrupting you:**
   ```sh
   shoe @ status working --progress=40 "Running integration tests"
   shoe @ status blocked --kind=question "Should I push the migration?"
   shoe @ status done "All checks passed"
   ```
4. **Open server preview URLs in your Mac's browser:** Inside SSH sessions, `$BROWSER` points to `shoe-open`, and agents can call `shoe @ open http://localhost:3000` to automatically forward the port and open the app on your Mac.
5. **Receive dragged screenshots over SSH:** Drag a screenshot or paste it (<kbd>⌘V</kbd>) into the agent's remote pane. Shoe uploads it over the SSH bridge and pastes the remote path right into the agent's prompt.

## Non-intrusive focus behavior

When an agent runs in an unfocused tab or split, anything it launches with `shoe @ launch` **never steals keyboard focus** from what you are currently typing. When you're ready to respond to waiting or finished agents, press <kbd>⇧⌘U</kbd> (**Window › Show Next Waiting Terminal**) to cycle directly through every terminal that needs your attention.
