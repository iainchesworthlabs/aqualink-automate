# Writing style

*For contributors who write or change text: the web UI, the command-line help, the Home Assistant add-on, and the documentation.*

The text in this project uses ASD-STE100 Simplified Technical English (STE). STE makes text easy to read for persons whose first language is not English, and easy to translate. The current standard is [Issue 9 (January 2025)](https://asd-ste100.org/about_STE.html).

This page gives the rules that have the most effect here, and the decisions that are specific to this project. It does not replace the standard. The standard also has a dictionary of approved words. If you have a copy, use it.

## Rules

| Rule | Do not write | Write |
| --- | --- | --- |
| Use a maximum of 20 words in an instruction, and 25 words in other sentences. | One long sentence with many clauses | Two or three short sentences |
| Give one instruction in each sentence. | Set the port and restart the app, then sign in. | 1. Set the port. 2. Restart the app. 3. Sign in. |
| Put the condition before the instruction. | Set 0 to disable the warning. | To disable the warning, set 0. |
| Use the active voice. | The token was not accepted. | The server did not accept the token. |
| Use simple tenses. | The controller has entered Service Mode. | The controller is in Service Mode. |
| Do not use contractions. | can't, doesn't | cannot, does not |
| Do not use "please". | Please try again. | Try again. |
| Do not use Latin abbreviations. | e.g. Pool | Example: Pool |
| Do not join sentences with a dash or a semicolon. | Command failed — check connection | Command failed. Check the connection. |
| Do not use idioms or jargon. | baked into the service, wired up | Say what occurs. |
| Use one word for one meaning. | clear, purge, flush, drop (for the same action) | Select one word and keep it. |

## Preferred words

| Do not use | Use |
| --- | --- |
| via | through, with |
| in order to | to |
| ensure | make sure |
| once (for a condition) | when, after |
| prior to | before |
| retry | try again |
| awaiting | waiting for |
| failed to load, could not load | cannot load |
| persist (a file) | store |
| on the fly, live (for a change) | immediately |

## Project decisions

- **Spelling is British English** ("colour", "centre", "licence"). STE uses American English, but British English is the rule for this app. See [the i18n key conventions](i18n.md#key-conventions).
- **Technical names stay as they are.** These include product names, protocol names, option names, JSON fields, and the terms that the panel shows ("Program", "Service Mode", "Set AquaPure").
- **Short labels can be fragments.** Buttons, headings, table cells, and status labels do not need a full sentence. A status label can use an "-ing" word ("Heating", "Checking…").
- **A dash can introduce a definition** in a list or a table cell.
- **HTTP `error` text does not change** for style only, because API clients can use it. Change the `error.<code>` text in the UI catalog as an alternative.
- **Some documents are not in scope:** `CHANGELOG.md` entries that are already released, the dated design records (`docs/design/`, `docs/auth-redesign.md`, `docs/logging-sinks-redesign.md`), the notes about protocol captures, licence texts, and source code comments.

## When you change UI text

If you change an English value and its meaning stays the same, do not change the translations. If the meaning changes, update each catalog in `assets/web/i18n/`. See [Web UI internationalization](i18n.md).
