# Post

Gmail, read and written from the keyboard, in your Omarchy theme.

![Post showing the inbox, a message, and its attachments](docs/screenshot.png)

Post is a main window with three panes: your Gmail folders and labels, the messages in the open one, and the message you're reading or writing. It follows the Omarchy theme, text size and language live, and keeps the connection open with IMAP IDLE, so new mail turns up as it arrives, with a desktop notification while Post is in the background.

Writing a message opens a window of its own, and so does a message you double-click (or open with `Enter`), so you can keep one open while you work through the rest.

## Looks

Settings (`Ctrl+,`) has two looks:

- **Standard**: a sans-serif font, rounded corners and two lines per message.
- **Terminal**: like Omarchy's terminal. Its monospace font, square corners, one line per message as mutt lists them (`N` new, `*` starred, `+` attachment), the headers as the message carries them, and an editor's status line.

![Post in the Terminal look](docs/terminal.png)

Settings also chooses whether messages are written in a window of their own (the default) or in the main window.

## Signing in

Post signs in with an **app password**, the way Google lets mail apps that aren't Google's in:

1. Turn on [2-Step Verification](https://myaccount.google.com/signinoptions/twosv) for your Google account.
2. Make an app password at [myaccount.google.com/apppasswords](https://myaccount.google.com/apppasswords).
3. Open Post and enter your Gmail address and that password.

The password goes into your keyring (GNOME Keyring, through `secret-tool`), never into a file. Your address and display name go in `~/.config/post/account.ini`. Signing out removes both.

## Keys

| Key | What it does |
| --- | --- |
| `j` `k` `↓` `↑` | Next or previous message |
| `Enter` / `Ctrl+O` / double-click | Open the message in a window of its own |
| `Space` / `Shift+Space` | Scroll the message |
| `1` … `9` | Go to a folder |
| `/` or `Ctrl+F` | Search, with Gmail's own syntax (`from:`, `has:attachment`, `older_than:1y`) |
| `Esc` | Clear the search, or close the message |
| `c` | Write a new message |
| `r` | Reply |
| `a` | Reply to all |
| `f` | Forward, attachments included |
| `e` | Archive |
| `#` or `Delete` | Move to Trash |
| `s` | Star or unstar |
| `u` | Mark read or unread |
| `o` | Open the original HTML in the browser |
| `Ctrl+Z` | Undo the last archive or trash |
| `Ctrl+R` | Reconnect |
| `Ctrl+,` | Settings |
| `?` or `F1` | Show the shortcuts |
| `q` / `Ctrl+Q` | Quit |

A message in a window of its own answers the same keys (`r`, `a`, `f`, `e`, `#`, `s`, `u`, `o`, `Space`), and `Esc` or `Ctrl+W` closes it. Archiving or trashing it closes it too.

While writing:

| Key | What it does |
| --- | --- |
| `Ctrl+Enter` | Send |
| `Ctrl+Shift+A` | Attach files |
| `Esc` / `Ctrl+W` | Close (asks first if you've written anything) |

## Reading mail

Messages show as plain text, with links you can click and quoted lines faded. HTML-only mail is turned into text without loading anything from the network, so tracking pixels stay dark; `o` opens the original in your browser when the layout matters. Click an attachment to open it, or its arrow to save a copy.

## Mail links

`post mailto:someone@example.com?subject=Hello` opens straight to a new message. Post's `.desktop` entry declares `x-scheme-handler/mailto`, so you can make it the default for mail links with:

```sh
xdg-mime default post.desktop x-scheme-handler/mailto
```

## Install

```sh
sudo pacman -S --needed qt6-base qt6-declarative qt6-svg qt6-wayland libsecret libnotify cmake base-devel
git clone https://github.com/NostraJames/post.git && cd post
bin/test                                    # build and run the test suite
cmake --install build --prefix ~/.local     # into the app launcher, no root needed
```

## Building

```sh
bin/build                         # into build/
bin/test                          # every test, offscreen
cmake --install build --prefix ~/.local   # into the app launcher
```

`./build/post --demo` opens the window with made-up mail and no network, for screenshots.

Post needs Qt 6 (base, declarative, SVG, Wayland), `libsecret` for `secret-tool`, and `libnotify` for `notify-send`. All of them are part of Omarchy.

## Security

See [SECURITY.md](SECURITY.md) to report a vulnerability privately.

## License

MIT. See [LICENSE](LICENSE).
