---
title: Persistent Sessions
description: Keep local shells, builds, scrollback, and window layouts alive across quits, crashes, updates, and Mac restarts with shoed.
section: Features
order: 1
---

When persistent sessions are enabled (the default), Shoe separates the **terminal window** from the **running process**:

- **`Shoe.app`** handles rendering, windows, tabs, splits, fonts, and keyboard/mouse input.
- **`shoed`** is a tiny background C daemon that owns the PTYs, runs foot's headless terminal state machine, and remembers your window/tab/split layout.

When you open a window, Shoe attaches to `shoed` over a local Unix socket (`~/Library/Application Support/shoe/sessions-<uid>.sock`). `shoed` sends a full snapshot of the terminal state (visible screen, scrollback history, cursor, title, working directory, and program status) and streams updates from there.

## Quitting Shoe vs. ending sessions

| Action | Shortcut | What happens |
| --- | --- | --- |
| **Shoe › Quit Shoe** | <kbd>⌘Q</kbd> | Closes the UI. `shoed` keeps every local shell, running command, and SSH bridge alive in the background. Reopening Shoe reattaches all windows, tabs, and splits immediately. |
| **Shoe › Quit and End Sessions** | <kbd>⌥⌘Q</kbd> | Terminates `shoed` and ends local sessions cleanly (equivalent to running without persistent sessions). |

> [!TIP]
> Even while Shoe is quit, background programs that finish, fail, or ask for input via [Program Status](status.md) or terminal notifications still deliver native macOS notifications.

## Mac restarts and shutdowns

When macOS shuts down or restarts, local processes cannot survive a reboot, so `shoed` saves each session's screen contents, scrollback, working directory, and window/tab/split layout into a state folder next to its socket (`sessions-<uid>.sock.state/`).

When you open Shoe after your Mac boots back up:
- Your exact **windows, tabs, and splits** reappear.
- Each pane restores its previous **scrollback and screen output** and launches a fresh shell in its saved **working directory**.
- Programs that support the **Program Resume Protocol (`OSC 7577`)** automatically resume inside your interactive shell.
- Any **remote SSH sessions** reconnect automatically to the still-running `shoed` on those servers (tracked in `sessions-<uid>.sock.kept`).

## Program Resume (OSC 7577)

Shoe implements the [Program Resume Protocol (OSC 7577)](https://www.superlogical.com/rex/docs/build/program-resume), allowing coding agents, editors, and TUIs to tell `shoed` how to bring them back after a Mac restart or daemon restart.

### How it works

1. For each persistent session, `shoed` generates a fresh, cryptographically random 256-bit token and places it in `OSC7577_TOKEN` in that session's initial environment. (Shoe never sets the token when running as `root`.)
2. A program that supports OSC 7577 (such as Pi >= 1.6.1, a Neovim session hook, or a wrapper script) sends an escape sequence containing its `pid`, current Unix `time`, base64-encoded `argv`, optional `cwd`, and a trailing SHA-256 `mac` computed over `<body>:<OSC7577_TOKEN>`.
3. `shoed` verifies the `mac`, checks the timestamp window (±60 seconds), validates the owning PID, and stores the record in memory.
4. When your Mac restarts, `shoed` saves the chosen resume record inside the private (`0600`) session state file. On the next start, Shoe passes the arguments as NUL-delimited data to your interactive shell (`zsh`, `bash`, or `fish`) via built-in shell integration, removes the one-shot file immediately, and runs the command with `command` (never parsed as shell code, so aliases, functions, and special characters cannot be hijacked). When you later exit the resumed program, you return cleanly to your shell in that directory.

### Example wrapper (`resume-wrap`)

Any command can participate in OSC 7577 with a small POSIX wrapper script:

```sh
#!/bin/sh
if [ -n "$OSC7577_TOKEN" ]; then
  args=$(for a in "$@"; do printf '%s' "$a" | base64 | tr -d '\n'; echo; done | paste -sd, -)
  cwd=$(printf '%s' "$PWD" | base64 | tr -d '\n')
  body=$(printf 'pid=%s:time=%s:argv=%s:cwd=%s' "$$" "$(date +%s)" "$args" "$cwd")
  mac=$(printf '%s:%s' "$body" "$OSC7577_TOKEN" | { sha256sum 2>/dev/null || shasum -a 256; } | cut -c1-64)
  printf '\033]7577;%s:mac=%s\033\\' "$body" "$mac" > /dev/tty
fi
unset OSC7577_TOKEN
exec "$@"
```

### Security & turning it off

- **Untrusted output cannot register commands:** Displayed text (`cat`, logs, remote output) does not know `OSC7577_TOKEN`, so reports with a missing or invalid `mac` are ignored.
- **No shell injection:** Arguments are stored and passed as raw NUL-separated bytes and executed directly without shell parsing.
- **One-shot restore:** Saved state files are deleted immediately when restored, so a crashing program is never retried in a loop.
- **Disable per config or menu:** Toggle **Shoe › Settings › Program Resume (New Windows)** or set `macos-program-resume=no` in [shoe.ini](configuration.md).

## Undo Close

Accidentally closed a pane or tab with a running process? Press <kbd>⌘Z</kbd> (**Edit › Undo Close**).

Instead of killing a closed pane immediately, Shoe detaches it and keeps its session alive in `shoed` for **5 seconds**. Pressing <kbd>⌘Z</kbd> within that window reopens the pane in its exact split/tab position with the running program and scrollback completely untouched.

> [!NOTE]
> For testing or scripting, the grace period can be overridden via the `SHOE_UNDO_CLOSE` environment variable (in seconds).

## Disabling persistent sessions

If you prefer traditional ephemeral terminals (each window directly owns its PTY with no daemon):

- Toggle **Shoe › Settings › Persistent Sessions (New Windows)**, or
- Set `macos-sessions=no` under `[main]` in `~/.config/shoe/shoe.ini`.

Note that [SSH Remotes](ssh.md) and **Undo Close** rely on `shoed`.
