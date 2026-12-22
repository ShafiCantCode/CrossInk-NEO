#include "FlashcardActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <cstdio>

#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {

constexpr int kVisibleStudyLines = 8;

std::string countLabel(const flashcards::DeckSummary& deck) {
  char label[48];
  snprintf(label, sizeof(label), tr(STR_FLASHCARD_DECK_COUNTS_FORMAT), deck.dueCards, deck.newCards);
  return label;
}

std::string progressLabel(int current, int total) {
  char label[32];
  snprintf(label, sizeof(label), "%d/%d", current, total);
  return label;
}

}  // namespace

void FlashcardActivity::onEnter() {
  Activity::onEnter();
  loadDeckList();
  requestUpdate();
}

void FlashcardActivity::loadDeckList() {
  flashcards::ensureDirectories();
  // Release any decks held for studying before the list is rebuilt.
  std::vector<flashcards::Deck>().swap(studyDecks);
  std::vector<StudyItem>().swap(reviewQueue);
  entries.clear();
  for (flashcards::DirEntry& dirEntry : flashcards::scanDirectory(browseDir)) {
    BrowseEntry item;
    if (!dirEntry.isFolder) {
      item.summary = flashcards::summarizeDeck(dirEntry.path);
    }
    item.entry = std::move(dirEntry);
    entries.push_back(std::move(item));
  }
  deckIndex = std::clamp(deckIndex, 0, std::max(0, static_cast<int>(entries.size()) - 1));
  screen = Screen::DeckSelect;
  errorMessage.clear();
}

void FlashcardActivity::startStudy(const std::string& path, bool isFolder) {
  studyPath = path;
  studyIsFolder = isFolder;
  skippedDecks = 0;
  std::vector<flashcards::Deck>().swap(studyDecks);
  std::vector<StudyItem>().swap(reviewQueue);

  std::vector<std::string> paths;
  if (isFolder) {
    paths = flashcards::scanDeckFilesIn(path, true);
    if (paths.size() > flashcards::kMaxFolderDecks) {
      skippedDecks = static_cast<int>(paths.size() - flashcards::kMaxFolderDecks);
      paths.resize(flashcards::kMaxFolderDecks);
    }
  } else {
    paths.push_back(path);
  }

  if (paths.empty()) {
    screen = Screen::Error;
    errorMessage = tr(STR_FLASHCARD_NO_DECKS_IN_FOLDER);
    requestUpdate();
    return;
  }

  std::string firstError;
  studyDecks.reserve(paths.size());
  for (const std::string& deckPath : paths) {
    flashcards::Deck loaded;
    std::string error;
    if (!flashcards::loadDeck(deckPath, loaded, &error)) {
      ++skippedDecks;
      if (firstError.empty()) firstError = error;
      continue;
    }
    flashcards::loadProgress(loaded, nullptr);
    flashcards::startSession(loaded);
    flashcards::saveProgress(loaded);
    studyDecks.push_back(std::move(loaded));
  }

  if (studyDecks.empty()) {
    screen = Screen::Error;
    errorMessage = firstError.empty() ? std::string(tr(STR_FLASHCARD_CANNOT_READ)) : firstError;
    requestUpdate();
    return;
  }

  // Interleave the decks: one due card from each deck in turn, so a folder is studied as one mixed session.
  std::vector<std::vector<int>> perDeck;
  perDeck.reserve(studyDecks.size());
  size_t total = 0;
  size_t longest = 0;
  for (const flashcards::Deck& loaded : studyDecks) {
    perDeck.push_back(flashcards::buildReviewQueue(loaded));
    total += perDeck.back().size();
    longest = std::max(longest, perDeck.back().size());
  }
  reviewQueue.reserve(total);
  for (size_t round = 0; round < longest; ++round) {
    for (size_t d = 0; d < perDeck.size(); ++d) {
      if (round < perDeck[d].size()) {
        StudyItem item;
        item.deckIndex = static_cast<uint16_t>(d);
        item.cardIndex = static_cast<uint16_t>(perDeck[d][round]);
        reviewQueue.push_back(item);
      }
    }
  }

  queueIndex = 0;
  againCount = 0;
  hardCount = 0;
  goodCount = 0;
  easyCount = 0;
  cardsUntilFullRefresh = SETTINGS.getRefreshFrequency();
  fullRefreshNextRender = false;
  easyLongPressFired = false;
  screen = reviewQueue.empty() ? Screen::Stats : Screen::CardFront;
  requestUpdate();
}

bool FlashcardActivity::loadCurrentCard(flashcards::Card& card, std::string* error) const {
  if (queueIndex < 0 || queueIndex >= static_cast<int>(reviewQueue.size())) return false;
  const StudyItem& item = reviewQueue[queueIndex];
  if (item.deckIndex >= studyDecks.size()) return false;
  const flashcards::Deck& source = studyDecks[item.deckIndex];
  if (item.cardIndex >= source.cardRefs.size()) return false;
  return flashcards::loadCard(source, item.cardIndex, card, error);
}

void FlashcardActivity::rateCurrentCard(flashcards::Rating rating) {
  flashcards::Card card;
  std::string error;
  if (!loadCurrentCard(card, &error)) {
    screen = Screen::Error;
    errorMessage = error.empty() ? tr(STR_FLASHCARD_CANNOT_READ) : error;
    requestUpdate();
    return;
  }

  flashcards::Deck& owner = studyDecks[reviewQueue[queueIndex].deckIndex];
  flashcards::applyRating(owner, card, rating);
  flashcards::saveProgress(owner);

  switch (rating) {
    case flashcards::Rating::Again:
      ++againCount;
      break;
    case flashcards::Rating::Easy:
      ++easyCount;
      break;
    case flashcards::Rating::Hard:
      ++hardCount;
      break;
    case flashcards::Rating::Good:
      ++goodCount;
      break;
  }

  markReviewedCardForRefreshCycle();
  ++queueIndex;
  if (queueIndex >= static_cast<int>(reviewQueue.size())) {
    finishSession();
  } else {
    screen = Screen::CardFront;
  }
  requestUpdate();
}

void FlashcardActivity::markReviewedCardForRefreshCycle() {
  if (cardsUntilFullRefresh <= 1) {
    fullRefreshNextRender = true;
    cardsUntilFullRefresh = SETTINGS.getRefreshFrequency();
  } else {
    --cardsUntilFullRefresh;
  }
}

void FlashcardActivity::displayWithRefreshPolicy() {
  if (fullRefreshNextRender) {
    renderer.displayBuffer(HalDisplay::HALF_REFRESH);
    fullRefreshNextRender = false;
    return;
  }
  renderer.displayBuffer();
}

void FlashcardActivity::finishSession() {
  screen = Screen::Stats;
}

void FlashcardActivity::loop() {
  if (screen == Screen::DeckSelect) {
    if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      if (browseDir != flashcards::kDeckDirectory) {
        browseDir = flashcards::parentDirectory(browseDir);
        deckIndex = 0;
        loadDeckList();
        requestUpdate();
      } else {
        onGoHome();
      }
      return;
    }

    const bool hasSelection = !entries.empty() && deckIndex >= 0 && deckIndex < static_cast<int>(entries.size());
    if (hasSelection && entries[deckIndex].entry.isFolder &&
        mappedInput.isPressed(MappedInputManager::Button::Confirm) &&
        mappedInput.getHeldTime() >= SETTINGS.getPowerButtonLongPressDuration()) {
      // Press and hold on a folder: study every deck inside it together.
      mappedInput.suppressNextConfirmRelease();
      startStudy(entries[deckIndex].entry.path, true);
      return;
    }

    if (mappedInput.wasReleased(MappedInputManager::Button::Confirm) && hasSelection) {
      const flashcards::DirEntry& selected = entries[deckIndex].entry;
      if (selected.isFolder) {
        browseDir = selected.path;
        deckIndex = 0;
        loadDeckList();
        requestUpdate();
      } else {
        startStudy(selected.path, false);
      }
      return;
    }
    if (!entries.empty()) {
      buttonNavigator.onNextRelease([this] {
        deckIndex = ButtonNavigator::nextIndex(deckIndex, static_cast<int>(entries.size()));
        requestUpdate();
      });
      buttonNavigator.onPreviousRelease([this] {
        deckIndex = ButtonNavigator::previousIndex(deckIndex, static_cast<int>(entries.size()));
        requestUpdate();
      });
    }
    return;
  }

  if (screen == Screen::CardFront) {
    if (easyLongPressFired && !mappedInput.isPressed(MappedInputManager::Button::Confirm)) {
      easyLongPressFired = false;
    }
    if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      loadDeckList();
      requestUpdate();
    } else if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      screen = Screen::CardBack;
      requestUpdate();
    }
    return;
  }

  if (screen == Screen::CardBack) {
    if (easyLongPressFired) {
      if (!mappedInput.isPressed(MappedInputManager::Button::Confirm)) {
        easyLongPressFired = false;
      }
      return;
    }

    if (mappedInput.isPressed(MappedInputManager::Button::Confirm) &&
        mappedInput.getHeldTime() >= SETTINGS.getPowerButtonLongPressDuration()) {
      easyLongPressFired = true;
      mappedInput.suppressNextConfirmRelease();
      rateCurrentCard(flashcards::Rating::Easy);
      return;
    }

    if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      screen = Screen::CardFront;
      requestUpdate();
    } else if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      rateCurrentCard(flashcards::Rating::Good);
    } else if (mappedInput.wasReleased(MappedInputManager::Button::Left) ||
               mappedInput.wasReleased(MappedInputManager::Button::Up)) {
      rateCurrentCard(flashcards::Rating::Again);
    } else if (mappedInput.wasReleased(MappedInputManager::Button::Right) ||
               mappedInput.wasReleased(MappedInputManager::Button::Down)) {
      rateCurrentCard(flashcards::Rating::Hard);
    }
    return;
  }

  if (screen == Screen::Stats || screen == Screen::Error) {
    if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      loadDeckList();
      requestUpdate();
    } else if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      if (screen == Screen::Stats && !reviewQueue.empty()) {
        startStudy(studyPath, studyIsFolder);
      } else {
        loadDeckList();
      }
      requestUpdate();
    }
  }
}

void FlashcardActivity::render(RenderLock&&) {
  renderer.clearScreen();
  switch (screen) {
    case Screen::DeckSelect:
      drawDeckSelect();
      break;
    case Screen::CardFront:
      drawStudyCard(false);
      break;
    case Screen::CardBack:
      drawStudyCard(true);
      break;
    case Screen::Stats:
      drawStats();
      break;
    case Screen::Error:
      drawMessage(tr(STR_FLASHCARDS), errorMessage, tr(STR_FLASHCARD_RELOAD));
      break;
  }
  displayWithRefreshPolicy();
}

void FlashcardActivity::drawDeckSelect() {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int pageWidth = renderer.getScreenWidth();
  const int pageHeight = renderer.getScreenHeight();
  const bool atRoot = browseDir == flashcards::kDeckDirectory;
  const std::string headerTitle = atRoot ? std::string(tr(STR_FLASHCARDS)) : flashcards::folderDisplayName(browseDir);
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.headerHeight}, headerTitle.c_str());

  const int listTop = metrics.topPadding + metrics.headerHeight + metrics.verticalSpacing;
  const int listHeight = pageHeight - listTop - metrics.buttonHintsHeight - metrics.verticalSpacing;

  if (entries.empty()) {
    char addDecksHint[160];
    snprintf(addDecksHint, sizeof(addDecksHint), tr(STR_FLASHCARD_ADD_DECKS_FORMAT), browseDir.c_str());
    drawWrappedCentered(addDecksHint, pageHeight / 2 - 20, pageWidth - 60, 4, UI_10_FONT_ID);
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    return;
  }

  GUI.drawList(
      renderer, Rect{0, listTop, pageWidth, listHeight}, static_cast<int>(entries.size()), deckIndex,
      [this](int index) { return entries[index].entry.name; },
      [this](int index) {
        const BrowseEntry& item = entries[index];
        if (item.entry.isFolder) {
          char folderText[64];
          snprintf(folderText, sizeof(folderText), tr(STR_FLASHCARD_FOLDER_DECKS_FORMAT),
                   static_cast<unsigned>(item.entry.deckCount));
          return std::string(folderText);
        }
        if (!item.summary.valid) return item.summary.error;
        char countText[24];
        snprintf(countText, sizeof(countText), tr(STR_FLASHCARD_CARD_COUNT_FORMAT),
                 static_cast<unsigned>(item.summary.totalCards));
        return std::string(countText);
      },
      [this](int index) { return entries[index].entry.isFolder ? Folder : Book; },
      [this](int index) {
        const BrowseEntry& item = entries[index];
        return (!item.entry.isFolder && item.summary.valid) ? countLabel(item.summary) : std::string();
      },
      false, [this](int index) { return !entries[index].entry.isFolder && !entries[index].summary.valid; });

  const bool folderSelected = entries[deckIndex].entry.isFolder;
  const char* confirmLabel = folderSelected ? tr(STR_FLASHCARD_OPEN) : tr(STR_FLASHCARD_STUDY);
  const auto labels = mappedInput.mapLabels(tr(STR_BACK), confirmLabel, tr(STR_FLASHCARD_UP), tr(STR_FLASHCARD_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void FlashcardActivity::drawStudyCard(bool showingBack) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int pageWidth = renderer.getScreenWidth();
  const int pageHeight = renderer.getScreenHeight();
  flashcards::Card card;
  std::string error;
  if (!loadCurrentCard(card, &error)) {
    drawMessage(tr(STR_FLASHCARDS), error.empty() ? tr(STR_FLASHCARD_CANNOT_READ) : error, tr(STR_BACK));
    return;
  }

  const std::string subtitle = progressLabel(queueIndex + 1, static_cast<int>(reviewQueue.size()));
  const std::string& cardDeckTitle = studyDecks[reviewQueue[queueIndex].deckIndex].title;
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.headerHeight}, cardDeckTitle.c_str(),
                 subtitle.c_str());

  const int labelY = metrics.topPadding + metrics.headerHeight + metrics.verticalSpacing + 8;
  renderer.drawCenteredText(SMALL_FONT_ID, labelY, showingBack ? tr(STR_FLASHCARD_ANSWER) : tr(STR_FLASHCARD_QUESTION));

  const int contentY = labelY + 34;
  const int contentHeight = pageHeight - contentY - metrics.buttonHintsHeight - 20;
  const int fontId = showingBack ? UI_10_FONT_ID : UI_12_FONT_ID;
  const std::string& text = showingBack ? card.back : card.front;
  const int lineHeight = renderer.getLineHeight(fontId);
  const int maxLines = std::max(2, std::min(kVisibleStudyLines, contentHeight / std::max(1, lineHeight + 4)));
  drawWrappedCentered(text, contentY, pageWidth - 50, maxLines, fontId, showingBack ? EpdFontFamily::REGULAR
                                                                                   : EpdFontFamily::BOLD);

  const auto labels =
      showingBack
          ? mappedInput.mapLabels(tr(STR_BACK), tr(STR_FLASHCARD_GOOD_EASY), tr(STR_FLASHCARD_AGAIN),
                                  tr(STR_FLASHCARD_HARD))
          : mappedInput.mapLabels(tr(STR_FLASHCARD_DECKS), tr(STR_FLASHCARD_FLIP), "", "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void FlashcardActivity::drawStats() {
  const int pageWidth = renderer.getScreenWidth();
  const int pageHeight = renderer.getScreenHeight();
  GUI.drawHeader(renderer, Rect{0, UITheme::getInstance().getMetrics().topPadding, pageWidth,
                                UITheme::getInstance().getMetrics().headerHeight},
                 tr(STR_FLASHCARD_SESSION));

  if (reviewQueue.empty()) {
    drawWrappedCentered(tr(STR_FLASHCARD_NO_CARDS_DUE), pageHeight / 2 - 30, pageWidth - 60, 3, UI_10_FONT_ID);
  } else {
    char stats[112];
    snprintf(stats, sizeof(stats), tr(STR_FLASHCARD_SESSION_STATS_FORMAT),
             static_cast<int>(reviewQueue.size()), againCount, hardCount, goodCount, easyCount);
    drawWrappedCentered(stats, pageHeight / 2 - 45, pageWidth - 60, 4, UI_10_FONT_ID);
  }
  if (skippedDecks > 0) {
    char skipped[64];
    snprintf(skipped, sizeof(skipped), tr(STR_FLASHCARD_SKIPPED_DECKS_FORMAT), skippedDecks);
    drawWrappedCentered(skipped, pageHeight / 2 + 70, pageWidth - 60, 2, SMALL_FONT_ID);
  }

  const auto labels =
      mappedInput.mapLabels(tr(STR_FLASHCARD_DECKS), reviewQueue.empty() ? "" : tr(STR_FLASHCARD_AGAIN), "", "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void FlashcardActivity::drawMessage(const char* title, const std::string& message, const char* confirmLabel) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int pageWidth = renderer.getScreenWidth();
  const int pageHeight = renderer.getScreenHeight();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.headerHeight}, title);
  drawWrappedCentered(message, pageHeight / 2 - 30, pageWidth - 60, 4, UI_10_FONT_ID);
  const auto labels = mappedInput.mapLabels(tr(STR_BACK), confirmLabel, "", "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void FlashcardActivity::drawWrappedCentered(const std::string& text, int y, int maxWidth, int maxLines, int fontId,
                                            EpdFontFamily::Style style) {
  std::vector<std::string> lines;
  size_t start = 0;
  while (start <= text.size() && static_cast<int>(lines.size()) < maxLines) {
    const size_t next = text.find('\n', start);
    const std::string segment = text.substr(start, next == std::string::npos ? std::string::npos : next - start);
    std::vector<std::string> wrapped = renderer.wrappedText(fontId, segment.c_str(), maxWidth,
                                                            maxLines - static_cast<int>(lines.size()), style);
    lines.insert(lines.end(), wrapped.begin(), wrapped.end());
    if (next == std::string::npos) break;
    start = next + 1;
  }

  const int lineHeight = renderer.getLineHeight(fontId) + 4;
  for (size_t i = 0; i < lines.size(); ++i) {
    renderer.drawCenteredText(fontId, y + static_cast<int>(i) * lineHeight, lines[i].c_str(), true, style);
  }
}
