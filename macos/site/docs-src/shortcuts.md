---
title: Keyboard Shortcuts
description: Default macOS keyboard shortcuts in Shoe and how to customize or unbind any menu action in shoe.ini.
section: Customize
order: 2
---

Every menu item in Shoe (including dynamic items such as settings, themes, hints, and remote SSH hosts) can be rebound or unbound without restarting the app.

## Changing a shortcut interactively

1. Choose **Shoe › Change a Shortcut…** (or search for it in the Command Palette with <kbd>⇧⌘P</kbd>).
2. Pick any command from the palette.
3. Press the new shortcut (must include <kbd>⌘</kbd>), or clear it to unbind.

Shoe writes the change to `[macos-shortcuts]` in `~/.config/shoe/shoe.ini` and applies it immediately. If the key was previously used by another Shoe menu item, that previous item is automatically unbound so there are no conflicts.

## Configuring `[macos-shortcuts]` in `shoe.ini`

You can also edit `[macos-shortcuts]` directly using the command's exact Command Palette title (`shoe @ commands` prints every valid title):

```ini
[macos-shortcuts]
New Tab=Cmd+t
Split Right=Cmd+d
Zoom Split=Cmd+Shift+Return
Theme: Dark: nord=Cmd+Option+n
Settings: Cursor: Beam=Cmd+Option+b
Quit Shoe=none
```

- **Modifier names:** `Cmd` / `Command` / `Super` / `Mod4`, `Option` / `Alt` / `Mod1`, `Ctrl` / `Control`, `Shift`.
- **Key names:** XKB key names (for example `t`, `Return`, `grave`, `bracketleft`, `Up`, `F5`).
- **`Cmd` requirement:** Every custom menu shortcut must include `Cmd` (or be `none`), so terminal programs and shells always receive plain keys, `Ctrl`, and `Option` chords without interference.
- **Global Quake hotkey:** Configured separately via `macos-quake-hotkey` under `[main]` (default: `Option+grave`).

> [!TIP]
> Terminal-level bindings (such as scrollback search mode, URL mode, or custom text bindings) can still be configured in upstream foot's `[key-bindings]`, `[search-bindings]`, `[url-bindings]`, and `[text-bindings]` sections.

## Default shortcuts

### Application & Configuration

| Shortcut | Action |
| --- | --- |
| <kbd>⌘,</kbd> | Edit `shoe.ini`… |
| <kbd>⇧⌘,</kbd> | Reload Configuration |
| <kbd>⇧⌘P</kbd> | Open Command Palette |
| <kbd>⌘Q</kbd> | Quit Shoe (keeps `shoed` sessions running) |
| <kbd>⌥⌘Q</kbd> | Quit and End Sessions |
| <kbd>⌘H</kbd> / <kbd>⌥⌘H</kbd> | Hide Shoe / Hide Others |

### Windows, Tabs & SSH

| Shortcut | Action |
| --- | --- |
| <kbd>⌘N</kbd> | New Window |
| <kbd>⌘T</kbd> | New Tab (in current directory / host) |
| <kbd>⌘W</kbd> | Close active split or tab |
| <kbd>⇧⌘W</kbd> | Close Window |
| <kbd>⌘Z</kbd> | Undo Close (reopen closed pane still running) |
| <kbd>⌘{</kbd> / <kbd>⌘}</kbd> | Show Previous / Next Tab |
| <kbd>⌥⌘{</kbd> / <kbd>⌥⌘}</kbd> | Move Tab Left / Right |
| <kbd>⇧⌘K</kbd> | Show SSH Connections & Forwarded Ports |
| <kbd>⌘P</kbd> | Switch Terminal (fuzzy switcher across all windows, tabs, splits, and remotes) |
| <kbd>⇧⌘U</kbd> | Show Next Waiting Terminal (blocked, done, or error) |
| <kbd>⌥`</kbd> | Toggle Global Quake Terminal (from any app) |
| <kbd>⌃⌘F</kbd> | Toggle Full Screen |

### Splits

| Shortcut | Action |
| --- | --- |
| <kbd>⌘D</kbd> | Split Right |
| <kbd>⇧⌘D</kbd> | Split Down |
| <kbd>⇧⌘↩</kbd> | Zoom Split (and toggle back) |
| <kbd>⌘[</kbd> / <kbd>⌘]</kbd> | Select Previous / Next Split |
| <kbd>⌥⌘↑</kbd> <kbd>↓</kbd> <kbd>←</kbd> <kbd>→</kbd> | Select Split Above / Below / Left / Right |
| <kbd>⇧⌥⌘↑</kbd> <kbd>↓</kbd> <kbd>←</kbd> <kbd>→</kbd> | Move Split Up / Down / Left / Right |
| <kbd>⌃⌘J</kbd> | Toggle Split Direction |
| <kbd>⌃⌘↑</kbd> <kbd>↓</kbd> <kbd>←</kbd> <kbd>→</kbd> | Move Divider (Resize Split) |
| <kbd>⌃⌘=</kbd> | Equalize Splits |

### Editing, View & Navigation

| Shortcut | Action |
| --- | --- |
| <kbd>⌘C</kbd> / <kbd>⌘V</kbd> | Copy / Paste |
| <kbd>⇧⌘V</kbd> | Paste Selection |
| <kbd>⌘F</kbd> | Find… |
| <kbd>⌘K</kbd> | Clear to Start |
| <kbd>⌥⌘K</kbd> | Clear Scrollback |
| <kbd>⌘+</kbd> / <kbd>⌘-</kbd> / <kbd>⌘0</kbd> | Bigger / Smaller / Default Font Size |
| <kbd>⇧⌘O</kbd> | Open URL or Path (keyboard hints) |
| <kbd>⌘</kbd> + Click | Open URL, `file:line`, or forward remote `localhost` port |
| <kbd>⌘↑</kbd> / <kbd>⌘↓</kbd> | Jump to Previous / Next Prompt (requires shell integration) |
| <kbd>⌃⇧H</kbd> | Show Scrollback in Pager |
| <kbd>⌃⇧G</kbd> | Show Command Output in Pager |
