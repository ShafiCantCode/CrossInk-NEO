# Flashcards

Study flashcard decks on the device from **Home > Flashcards**.

## Decks

Put `.tsv` or `.csv` files in `/flashcards/` on the SD card (File Transfer, WebDAV
or a card reader).

## Folders (sub-decks)

Create folders inside `/flashcards/` (for example `/flashcards/Spanish/`) and put decks
in them. Folders can be nested up to four levels deep.

- **Press** Confirm on a folder to open it and pick a single deck.
- **Press and hold** Confirm on a folder to study every deck inside it (including nested
  folders) together. Cards are mixed by taking one due card from each deck in turn.
- Progress is stored per deck, so a deck's schedule is the same whether you study it
  alone or as part of its folder.
- Studying a folder loads at most 16 decks. Decks that cannot be loaded (error or low
  memory) are skipped, and the session summary says how many.
- Folder names starting with `.` are ignored. Each line is `front<TAB>back` (TSV) or `front,back` (CSV).
An example is in `docs/flashcards/test_deck.csv`. Limits: 512 KB per deck file
and 300 cards loaded per session.

## Studying

- **Confirm** flips the card, then rate it: Again / Hard / Good (Confirm) / Easy
  (long-press Confirm).
- Scheduling is SM-2-like and counted in study sessions, not calendar days.
- Progress is stored in `/.crosspoint/flashcards/progress/` (do not edit by hand).
  Editing a deck file keeps progress for unchanged cards.
- The e-ink full-refresh cadence follows Settings > Display > Refresh Frequency.

## Web deck management

Start File Transfer, open the device's web address, and choose **Flashcards**:

- Upload `.tsv`/`.csv` decks, or import an Anki `.apkg` (converted in the browser).
- Per-deck stats and card list, rename, reset progress, and delete.
- Export progress to a JSON file and import it back (merged by card).

Decks also appear in the normal File Manager under `/flashcards`.
