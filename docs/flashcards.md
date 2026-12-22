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

## Confidence

Every deck and folder in the list shows a confidence percentage on the right. It answers
"how well do I know this?", counting every card in the deck:

- A card you have never reviewed scores 0.
- A card whose last answer was Again scores 20.
- Otherwise the score starts from the card's review interval: 30 (interval 1), 45 (2),
  55 (3), 70 (4-7), 85 (8-15) and 100 (16 or more).
- That is then multiplied by how well the card has been answered over its whole history:
  Good and Easy count fully, Hard counts as 40% and Again as nothing, with a floor of 20%.
  A card you always answer Hard therefore settles around 40% however long its interval
  grows, and it recovers as you start answering Good.
- A deck's confidence is the average score of all its cards. A folder's confidence is the
  average over every card in all of its decks, so bigger decks count for more.

### Decay

With **Confidence decay** switched on (Flashcard settings, on by default), a card's score
fades the longer it goes without a review, so decks you have neglected drift down and show
you what to study next. The score halves every `4 + 2 x interval` days since the card was
last reviewed: a freshly learned card (interval 2) halves in 8 days, a card with an
interval of 12 halves in 28 days.

- It needs the device clock. The settings row says "ON (clock not set)" until the clock
  is set (connect to Wi-Fi once); without a clock nothing decays.
- Each card's review date is saved with your progress. Progress saved by an older version
  has no dates, so those cards start fading from the first time you study that deck after
  updating. Until then they do not decay.
- Decay only changes the percentage shown, not when cards are due.
- Switching it off shows the undecayed scores again. Nothing is lost either way.

New cards pull the percentage down, so it grows as you work through a deck. The deck rows
show "cards - due / new" underneath. Folders list at most 32 decks in their percentage.
The web page shows the same value for each deck.

## Buttons and orientation

At the bottom of the top-level deck list, **Flashcard settings** opens the controls:

- **Orientation**: Portrait, Landscape CW, Portrait 180 or Landscape CCW. Press Confirm to
  cycle. Flashcards use it while you study and CrossInk returns to portrait afterwards.
- **Flip card, Again, Hard, Good, Easy, Back**: select one and press Confirm, then press
  the button you want. **Hold** the button to bind a long press instead of a short press.
  Waiting 10 seconds cancels.
- **Confidence decay**: On or Off, press Confirm to toggle.
- **Reset buttons to default** restores the original button layout (orientation and the
  decay setting are kept).

Defaults: Confirm flips and rates Good, holding Confirm rates Easy, Left/Up is Again,
Right/Down is Hard, and Back goes back (to the deck list from a question, to the
question from an answer).

Rules:

- Any of Back, Confirm, Left, Right, Up and Down can be used, as a short press or a hold.
  The same button can have both, for example short = Good and hold = Easy.
- Flip only applies on the question screen; the four ratings only apply on the answer
  screen. So Flip and Good can share a button.
- Binding a button that another action on the same screen already uses takes it from that
  action. Flip, Good and Back always keep a button; if the one you picked is the last
  button of one of those, you are asked to move that action first.
- In portrait the on-screen hints follow your layout. In landscape the buttons are on the
  side of the screen, so the assignments are listed as text along the bottom instead.
- Settings are saved in `/.crosspoint/flashcards/controls.bin`.

## Web deck management

Start File Transfer, open the device's web address, and choose **Flashcards**:

- Upload `.tsv`/`.csv` decks, or import an Anki `.apkg` (converted in the browser).
- Per-deck stats and card list, rename, reset progress, and delete.
- Export progress to a JSON file and import it back (merged by card).

Decks also appear in the normal File Manager under `/flashcards`.
