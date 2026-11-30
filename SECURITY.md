# Security Policy

Post signs in to your Gmail and reads mail from anyone, so security reports are taken seriously.

## Reporting a vulnerability

Please **do not open a public issue**. Report privately through GitHub:
**Security → Report a vulnerability** on this repository
(<https://github.com/NostraJames/post/security/advisories/new>).

Include what you found, how to reproduce it, and the version or commit you tested.
You should get a reply within a week.

## Scope

- Handling of your Gmail app password and the keyring
- IMAP and SMTP connections (TLS)
- Parsing and display of untrusted mail: MIME, HTML, links, attachment names
- Files Post writes (`~/.config/post/`, attachments under `$XDG_RUNTIME_DIR/post/`)

## Design notes

- The app password lives only in your keyring (via `secret-tool`, passed on stdin, never on the command line or in a file).
- IMAP and SMTP use TLS; certificate errors are never ignored.
- Mail is shown as escaped plain text. HTML-only mail is converted without loading remote content, so tracking pixels never fire.
- Only `http`, `https` and `mailto` links are made clickable.
- Attachment names are sanitized so they can't write outside their folder.
- External commands are started with argument lists, never through a shell.

## Before you report

An app password grants full access to your mailbox. If you think yours leaked, revoke it at
<https://myaccount.google.com/apppasswords> first.
