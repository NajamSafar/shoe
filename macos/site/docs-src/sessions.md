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
- Any **remote SSH sessions** reconnect automatically to the still-running `shoed` on those servers (tracked in `sessions-<uid>.sock.kept`).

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
