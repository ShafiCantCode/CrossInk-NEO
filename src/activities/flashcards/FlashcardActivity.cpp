#include "FlashcardActivity.h"

#include <Arduino.h>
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

constexpr unsigned long kCaptureTimeoutMs = 10000;
// A folder percentage covers at most this many decks, to keep opening the list quick.
constexpr size_t kMaxConfidenceDecks = 32;
constexpr int kSettingsRowCount = 2 + flashcards::kActionCount + 1;  // orientation, decay, actions, reset
constexpr int kFirstActionRow = 2;

GfxRenderer::Orientation toRendererOrientation(const uint8_t orientation) {
  switch (orientation) {
    case 1:
      return GfxRenderer::LandscapeClockwise;
    case 2:
      return GfxRenderer::PortraitInverted;
    case 3:
      return GfxRenderer::LandscapeCounterClockwise;
    default:
      return GfxRenderer::Portrait;
  }
}

const char* orientationName(const uint8_t orientation) {
  switch (orientation) {
    case 1:
      return tr(STR_LANDSCAPE_CW);
    case 2:
      return tr(STR_ORIENTATION_INVERTED);
    case 3:
      return tr(STR_LANDSCAPE_CCW);
    default:
      return tr(STR_PORTRAIT);
  }
}

// Action names. Back reads "Decks" on the question screen, where it returns to the deck list.
const char* actionName(const flashcards::Action action, const bool backMeansDecks = false) {
  switch (action) {
    case flashcards::Action::Flip:
      return tr(STR_FLASHCARD_ACTION_FLIP);
    case flashcards::Action::Again:
      return tr(STR_FLASHCARD_AGAIN);
    case flashcards::Action::Hard:
      return tr(STR_FLASHCARD_HARD);
    case flashcards::Action::Good:
      return tr(STR_FLASHCARD_ACTION_GOOD);
    case flashcards::Action::Easy:
      return tr(STR_FLASHCARD_ACTION_EASY);
    case flashcards::Action::Back:
      return backMeansDecks ? tr(STR_FLASHCARD_DECKS) : tr(STR_BACK);
    case flashcards::Action::Count:
      break;
  }
  return "";
}

const char* buttonName(const uint8_t button) {
  switch (button) {
    case 0:
      return tr(STR_BACK);
    case 1:
      return tr(STR_CONFIRM);
    case 2:
      return tr(STR_FLASHCARD_BTN_LEFT);
    case 3:
      return tr(STR_FLASHCARD_BTN_RIGHT);
    case 4:
      return tr(STR_FLASHCARD_UP);
    case 5:
      return tr(STR_FLASHCARD_DOWN);
    default:
      return "";
  }
}

std::string bindingText(const flashcards::Binding& binding) {
  if (!binding.isSet()) return "";
  if (!binding.hold) return buttonName(binding.button);
  char text[48];
  snprintf(text, sizeof(text), tr(STR_FLASHCARD_HOLD_FORMAT), buttonName(binding.button));
  return text;
}

std::string actionBindingsText(const flashcards::Controls& controls, const flashcards::Action action) {
  std::string text;
  for (const flashcards::Binding& slot : controls.slots[static_cast<int>(action)]) {
    if (!slot.isSet()) continue;
    if (!text.empty()) text += ", ";
    text += bindingText(slot);
  }
  return text.empty() ? std::string(tr(STR_FLASHCARD_NOT_SET)) : text;
}

std::string progressLabel(int current, int total) {
  char label[32];
  snprintf(label, sizeof(label), "%d/%d", current, total);
  return label;
}

}  // namespace

void FlashcardActivity::onEnter() {
  Activity::onEnter();
  flashcards::loadControls(controls);
  flashcards::setConfidenceDecayEnabled(controls.decayEnabled);
  holdMask = 0;
  renderer.setOrientation(toRendererOrientation(controls.orientation));
  mappedInput.setMenuMode(true);
  loadDeckList();
  requestUpdate();
}

void FlashcardActivity::onExit() {
  Activity::onExit();
  // The rest of the UI is portrait.
  renderer.setOrientation(GfxRenderer::Portrait);
}

void FlashcardActivity::applyOrientation() {
  RenderLock lock(*this);
  renderer.setOrientation(toRendererOrientation(controls.orientation));
  mappedInput.setMenuMode(true);
}

int FlashcardActivity::hintsHeight() const {
  if (!isLandscape()) return UITheme::getInstance().getMetrics().buttonHintsHeight;
  return renderer.getLineHeight(SMALL_FONT_ID) * 2 + 12;
}

uint8_t FlashcardActivity::folderConfidence(const std::string& folderPath) {
  uint32_t points = 0;
  uint32_t cards = 0;
  size_t counted = 0;
  for (const std::string& deckPath : flashcards::scanDeckFilesIn(folderPath, true)) {
    if (counted++ >= kMaxConfidenceDecks) break;
    auto cached = confidenceCache.find(deckPath);
    if (cached == confidenceCache.end()) {
      const flashcards::DeckSummary summary = flashcards::summarizeDeck(deckPath);
      ConfidenceTotals totals;
      if (summary.valid) {
        totals.points = summary.confidencePoints;
        totals.cards = summary.totalCards;
      }
      cached = confidenceCache.emplace(deckPath, totals).first;
    }
    points += cached->second.points;
    cards += cached->second.cards;
  }
  return flashcards::confidencePercent(points, cards);
}

void FlashcardActivity::loadDeckList() {
  flashcards::ensureDirectories();
  // Release any decks held for studying before the list is rebuilt.
  std::vector<flashcards::Deck>().swap(studyDecks);
  std::vector<StudyItem>().swap(reviewQueue);
  entries.clear();
  for (flashcards::DirEntry& dirEntry : flashcards::scanDirectory(browseDir)) {
    BrowseEntry item;
    if (dirEntry.isFolder) {
      item.folderConfidence = folderConfidence(dirEntry.path);
    } else {
      item.summary = flashcards::summarizeDeck(dirEntry.path);
      ConfidenceTotals totals;
      if (item.summary.valid) {
        totals.points = item.summary.confidencePoints;
        totals.cards = item.summary.totalCards;
      }
      confidenceCache[dirEntry.path] = totals;
    }
    item.entry = std::move(dirEntry);
    entries.push_back(std::move(item));
  }
  deckIndex = std::clamp(deckIndex, 0, std::max(0, rowCount() - 1));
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

  // Reviewing changes these decks' progress, so their cached confidence is out of date.
  for (const std::string& deckPath : paths) confidenceCache.erase(deckPath);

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

void FlashcardActivity::suppressRelease(const uint8_t buttonIndex) {
  const auto button = static_cast<MappedInputManager::Button>(buttonIndex);
  switch (button) {
    case MappedInputManager::Button::Back:
      mappedInput.suppressNextBackRelease();
      break;
    case MappedInputManager::Button::Confirm:
      mappedInput.suppressNextConfirmRelease();
      break;
    case MappedInputManager::Button::Left:
    case MappedInputManager::Button::Right:
      mappedInput.suppressNextFrontRelease(button);
      break;
    case MappedInputManager::Button::Up:
    case MappedInputManager::Button::Down:
      mappedInput.suppressNextSideRelease(button);
      break;
    default:
      break;
  }
}

void FlashcardActivity::performAction(const flashcards::Action action) {
  switch (action) {
    case flashcards::Action::Flip:
      screen = Screen::CardBack;
      requestUpdate();
      break;
    case flashcards::Action::Back:
      if (screen == Screen::CardBack) {
        screen = Screen::CardFront;
        requestUpdate();
      } else {
        loadDeckList();
        requestUpdate();
      }
      break;
    case flashcards::Action::Again:
      rateCurrentCard(flashcards::Rating::Again);
      break;
    case flashcards::Action::Hard:
      rateCurrentCard(flashcards::Rating::Hard);
      break;
    case flashcards::Action::Good:
      rateCurrentCard(flashcards::Rating::Good);
      break;
    case flashcards::Action::Easy:
      rateCurrentCard(flashcards::Rating::Easy);
      break;
    case flashcards::Action::Count:
      break;
  }
}

void FlashcardActivity::handleStudyInput() {
  const flashcards::Context context =
      screen == Screen::CardFront ? flashcards::Context::Front : flashcards::Context::Answer;
  const unsigned long holdMs = SETTINGS.getPowerButtonLongPressDuration();

  for (uint8_t index = 0; index < flashcards::kBindableButtons; ++index) {
    const auto button = static_cast<MappedInputManager::Button>(index);
    const uint8_t bit = static_cast<uint8_t>(1u << index);

    if (holdMask & bit) {
      // A hold already fired for this press. Ignore it until the button is let go.
      if (!mappedInput.isPressed(button)) holdMask &= static_cast<uint8_t>(~bit);
      continue;
    }

    flashcards::Action action;
    if (mappedInput.isPressed(button) && mappedInput.getHeldTime() >= holdMs &&
        flashcards::resolveAction(controls, context, index, true, action)) {
      holdMask |= bit;
      suppressRelease(index);
      performAction(action);
      return;
    }

    if (mappedInput.wasReleased(button) && flashcards::resolveAction(controls, context, index, false, action)) {
      performAction(action);
      return;
    }
  }
}

void FlashcardActivity::activateSettingsRow() {
  if (settingsIndex == 0) {
    controls.orientation = static_cast<uint8_t>((controls.orientation + 1) % flashcards::kOrientationCount);
    flashcards::saveControls(controls);
    applyOrientation();
    notice.clear();
  } else if (settingsIndex == 1) {
    controls.decayEnabled = !controls.decayEnabled;
    flashcards::saveControls(controls);
    flashcards::setConfidenceDecayEnabled(controls.decayEnabled);
    confidenceCache.clear();  // cached folder totals were computed with the old setting
    notice.clear();
  } else if (settingsIndex < kFirstActionRow + flashcards::kActionCount) {
    captureAction = static_cast<flashcards::Action>(settingsIndex - kFirstActionRow);
    captureStartedAt = millis();
    screen = Screen::Capture;
  } else {
    const uint8_t orientation = controls.orientation;
    const bool decayEnabled = controls.decayEnabled;
    controls = flashcards::defaultControls();
    controls.orientation = orientation;
    controls.decayEnabled = decayEnabled;
    flashcards::saveControls(controls);
    notice = tr(STR_FLASHCARD_CONTROLS_RESET);
  }
  requestUpdate();
}

void FlashcardActivity::loop() {
  if (screen == Screen::DeckSelect) {
    if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      if (!atRoot()) {
        browseDir = flashcards::parentDirectory(browseDir);
        deckIndex = 0;
        loadDeckList();
        requestUpdate();
      } else {
        onGoHome();
      }
      return;
    }

    const bool hasEntry = deckIndex >= 0 && deckIndex < static_cast<int>(entries.size());
    if (hasEntry && entries[deckIndex].entry.isFolder &&
        mappedInput.isPressed(MappedInputManager::Button::Confirm) &&
        mappedInput.getHeldTime() >= SETTINGS.getPowerButtonLongPressDuration()) {
      // Press and hold on a folder: study every deck inside it together.
      holdMask |= static_cast<uint8_t>(1u << static_cast<uint8_t>(MappedInputManager::Button::Confirm));
      mappedInput.suppressNextConfirmRelease();
      startStudy(entries[deckIndex].entry.path, true);
      return;
    }

    if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      if (isSettingsRow(deckIndex)) {
        screen = Screen::Settings;
        settingsIndex = 0;
        notice.clear();
        requestUpdate();
      } else if (hasEntry) {
        const flashcards::DirEntry& selected = entries[deckIndex].entry;
        if (selected.isFolder) {
          browseDir = selected.path;
          deckIndex = 0;
          loadDeckList();
          requestUpdate();
        } else {
          startStudy(selected.path, false);
        }
      }
      return;
    }
    if (rowCount() > 0) {
      buttonNavigator.onNextRelease([this] {
        deckIndex = ButtonNavigator::nextIndex(deckIndex, rowCount());
        requestUpdate();
      });
      buttonNavigator.onPreviousRelease([this] {
        deckIndex = ButtonNavigator::previousIndex(deckIndex, rowCount());
        requestUpdate();
      });
    }
    return;
  }

  if (screen == Screen::CardFront || screen == Screen::CardBack) {
    handleStudyInput();
    return;
  }

  if (screen == Screen::Settings) {
    if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      notice.clear();
      loadDeckList();
      requestUpdate();
      return;
    }
    if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      activateSettingsRow();
      return;
    }
    buttonNavigator.onNextRelease([this] {
      settingsIndex = ButtonNavigator::nextIndex(settingsIndex, kSettingsRowCount);
      notice.clear();
      requestUpdate();
    });
    buttonNavigator.onPreviousRelease([this] {
      settingsIndex = ButtonNavigator::previousIndex(settingsIndex, kSettingsRowCount);
      notice.clear();
      requestUpdate();
    });
    return;
  }

  if (screen == Screen::Capture) {
    const unsigned long holdMs = SETTINGS.getPowerButtonLongPressDuration();
    for (uint8_t index = 0; index < flashcards::kBindableButtons; ++index) {
      const auto button = static_cast<MappedInputManager::Button>(index);
      if (!mappedInput.wasReleased(button)) continue;
      const flashcards::Binding binding{index, mappedInput.getHeldTime() >= holdMs};
      flashcards::Action blocked = flashcards::Action::Back;
      const flashcards::BindResult result = flashcards::bindAction(controls, captureAction, binding, &blocked);
      if (result == flashcards::BindResult::Ok) {
        flashcards::saveControls(controls);
        notice.clear();
      } else {
        char message[64];
        snprintf(message, sizeof(message), tr(STR_FLASHCARD_KEEP_BUTTON_FORMAT), actionName(blocked));
        notice = message;
      }
      screen = Screen::Settings;
      requestUpdate();
      return;
    }
    if (millis() - captureStartedAt > kCaptureTimeoutMs) {
      screen = Screen::Settings;
      requestUpdate();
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
    case Screen::Settings:
      drawSettings();
      break;
    case Screen::Capture:
      drawCapture();
      break;
  }
  displayWithRefreshPolicy();
}

void FlashcardActivity::drawDeckSelect() {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int pageWidth = renderer.getScreenWidth();
  const int pageHeight = renderer.getScreenHeight();
  const std::string headerTitle = atRoot() ? std::string(tr(STR_FLASHCARDS)) : flashcards::folderDisplayName(browseDir);
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.headerHeight}, headerTitle.c_str());

  const int listTop = metrics.topPadding + metrics.headerHeight + metrics.verticalSpacing;
  const int listHeight = pageHeight - listTop - hintsHeight() - metrics.verticalSpacing;

  if (entries.empty()) {
    char addDecksHint[160];
    snprintf(addDecksHint, sizeof(addDecksHint), tr(STR_FLASHCARD_ADD_DECKS_FORMAT), browseDir.c_str());
    // At the top level the settings row sits at the top of the list, so the hint goes lower down.
    drawWrappedCentered(addDecksHint, atRoot() ? pageHeight / 2 : pageHeight / 2 - 20, pageWidth - 60, 4,
                        UI_10_FONT_ID);
  }

  const int rows = rowCount();
  if (rows == 0) {
    drawHints(tr(STR_BACK), "", "", "", nullptr, nullptr, false);
    return;
  }

  GUI.drawList(
      renderer, Rect{0, listTop, pageWidth, listHeight}, rows, deckIndex,
      [this](int index) {
        if (isSettingsRow(index)) return std::string(tr(STR_FLASHCARD_SETTINGS));
        return entries[index].entry.name;
      },
      [this](int index) {
        if (isSettingsRow(index)) return std::string(tr(STR_FLASHCARD_SETTINGS_HINT));
        const BrowseEntry& item = entries[index];
        if (item.entry.isFolder) {
          char folderText[64];
          snprintf(folderText, sizeof(folderText), tr(STR_FLASHCARD_FOLDER_DECKS_FORMAT),
                   static_cast<unsigned>(item.entry.deckCount));
          return std::string(folderText);
        }
        if (!item.summary.valid) return item.summary.error;
        char detailText[64];
        snprintf(detailText, sizeof(detailText), tr(STR_FLASHCARD_DECK_DETAIL_FORMAT),
                 static_cast<unsigned>(item.summary.totalCards), static_cast<unsigned>(item.summary.dueCards),
                 static_cast<unsigned>(item.summary.newCards));
        return std::string(detailText);
      },
      [this](int index) {
        if (isSettingsRow(index)) return UIIcon::Settings;
        return entries[index].entry.isFolder ? UIIcon::Folder : UIIcon::Book;
      },
      [this](int index) {
        if (isSettingsRow(index)) return std::string();
        const BrowseEntry& item = entries[index];
        if (!item.entry.isFolder && !item.summary.valid) return std::string();
        char confidenceText[16];
        snprintf(confidenceText, sizeof(confidenceText), tr(STR_FLASHCARD_CONFIDENCE_FORMAT),
                 static_cast<unsigned>(item.entry.isFolder ? item.folderConfidence : item.summary.confidencePercent));
        return std::string(confidenceText);
      },
      false,
      [this](int index) {
        return !isSettingsRow(index) && !entries[index].entry.isFolder && !entries[index].summary.valid;
      });

  const bool opensSomething = isSettingsRow(deckIndex) || entries[deckIndex].entry.isFolder;
  const char* confirmLabel = opensSomething ? tr(STR_FLASHCARD_OPEN) : tr(STR_FLASHCARD_STUDY);
  drawHints(tr(STR_BACK), confirmLabel, tr(STR_FLASHCARD_UP), tr(STR_FLASHCARD_DOWN), nullptr, nullptr, false);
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
  const int contentHeight = pageHeight - contentY - hintsHeight() - 20;
  const int fontId = showingBack ? UI_10_FONT_ID : UI_12_FONT_ID;
  const std::string& text = showingBack ? card.back : card.front;
  const int lineHeight = renderer.getLineHeight(fontId);
  const int maxLines = std::max(2, std::min(kVisibleStudyLines, contentHeight / std::max(1, lineHeight + 4)));
  drawWrappedCentered(text, contentY, pageWidth - 50, maxLines, fontId, showingBack ? EpdFontFamily::REGULAR
                                                                                   : EpdFontFamily::BOLD);

  const flashcards::Context context = showingBack ? flashcards::Context::Answer : flashcards::Context::Front;
  std::string buttonLabels[flashcards::kBindableButtons];
  for (uint8_t index = 0; index < flashcards::kBindableButtons; ++index) {
    buttonLabels[index] = labelForButton(context, index);
  }
  drawHints(buttonLabels[0].c_str(), buttonLabels[1].c_str(), buttonLabels[2].c_str(), buttonLabels[3].c_str(),
            buttonLabels[4].c_str(), buttonLabels[5].c_str());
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

  const char* againLabel = reviewQueue.empty() ? "" : tr(STR_FLASHCARD_AGAIN);
  drawHints(tr(STR_FLASHCARD_DECKS), againLabel, "", "", nullptr, nullptr, false);
}

void FlashcardActivity::drawMessage(const char* title, const std::string& message, const char* confirmLabel) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int pageWidth = renderer.getScreenWidth();
  const int pageHeight = renderer.getScreenHeight();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.headerHeight}, title);
  drawWrappedCentered(message, pageHeight / 2 - 30, pageWidth - 60, 4, UI_10_FONT_ID);
  drawHints(tr(STR_BACK), confirmLabel, "", "", nullptr, nullptr, false);
}

std::string FlashcardActivity::labelForButton(const flashcards::Context context, const uint8_t buttonIndex) const {
  flashcards::Action shortAction;
  flashcards::Action holdAction;
  const bool hasShort = flashcards::resolveAction(controls, context, buttonIndex, false, shortAction);
  const bool hasHold = flashcards::resolveAction(controls, context, buttonIndex, true, holdAction);
  const bool backMeansDecks = context == flashcards::Context::Front;
  if (hasShort && hasHold) {
    return std::string(actionName(shortAction, backMeansDecks)) + "/" + actionName(holdAction, backMeansDecks);
  }
  if (hasShort) return actionName(shortAction, backMeansDecks);
  if (hasHold) {
    char text[48];
    snprintf(text, sizeof(text), tr(STR_FLASHCARD_HOLD_FORMAT), actionName(holdAction, backMeansDecks));
    return text;
  }
  return "";
}

// Portrait uses the usual boxes above the front buttons. In landscape those buttons sit on the side of the screen,
// so the assignments are listed as a line of text instead.
void FlashcardActivity::drawHints(const char* back, const char* confirm, const char* left, const char* right,
                                  const char* up, const char* down, const bool legendIncludesNavigation) {
  if (!isLandscape()) {
    const auto labels = mappedInput.mapLabels(back, confirm, left, right);
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    return;
  }

  struct Item {
    const char* name;
    const char* label;
  };
  const Item items[] = {{buttonName(0), back},  {buttonName(1), confirm},
                        {buttonName(2), left},  {buttonName(3), right},
                        {buttonName(4), up},    {buttonName(5), down}};
  std::string legend;
  for (int i = 0; i < 6; ++i) {
    if (!legendIncludesNavigation && i >= 2) break;
    if (items[i].label == nullptr || items[i].label[0] == '\0') continue;
    if (!legend.empty()) legend += "   ";
    legend += items[i].name;
    legend += ": ";
    legend += items[i].label;
  }
  drawWrappedCentered(legend, renderer.getScreenHeight() - hintsHeight() + 4, renderer.getScreenWidth() - 40, 2,
                      SMALL_FONT_ID);
}

void FlashcardActivity::drawSettings() {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int pageWidth = renderer.getScreenWidth();
  const int pageHeight = renderer.getScreenHeight();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.headerHeight}, tr(STR_FLASHCARD_SETTINGS),
                 notice.empty() ? nullptr : notice.c_str());

  const int listTop = metrics.topPadding + metrics.headerHeight + metrics.verticalSpacing;
  const int listHeight = pageHeight - listTop - hintsHeight() - metrics.verticalSpacing;
  GUI.drawList(
      renderer, Rect{0, listTop, pageWidth, listHeight}, kSettingsRowCount, settingsIndex,
      [this](int index) {
        if (index == 0) return std::string(tr(STR_ORIENTATION));
        if (index == 1) return std::string(tr(STR_FLASHCARD_DECAY));
        if (index < kFirstActionRow + flashcards::kActionCount) {
          return std::string(actionName(static_cast<flashcards::Action>(index - kFirstActionRow)));
        }
        return std::string(tr(STR_FLASHCARD_RESET_CONTROLS));
      },
      nullptr, nullptr,
      [this](int index) {
        if (index == 0) return std::string(orientationName(controls.orientation));
        if (index == 1) {
          if (!controls.decayEnabled) return std::string(tr(STR_OFF));
          return std::string(flashcards::currentDay() == 0 ? tr(STR_FLASHCARD_DECAY_NO_CLOCK) : tr(STR_ON));
        }
        if (index < kFirstActionRow + flashcards::kActionCount) {
          return actionBindingsText(controls, static_cast<flashcards::Action>(index - kFirstActionRow));
        }
        return std::string();
      },
      true);

  drawHints(tr(STR_BACK), tr(STR_FLASHCARD_CHANGE), tr(STR_FLASHCARD_UP), tr(STR_FLASHCARD_DOWN), nullptr, nullptr,
            false);
}

void FlashcardActivity::drawCapture() {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int pageWidth = renderer.getScreenWidth();
  const int pageHeight = renderer.getScreenHeight();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.headerHeight}, tr(STR_FLASHCARD_SETTINGS));

  char prompt[128];
  snprintf(prompt, sizeof(prompt), tr(STR_FLASHCARD_CAPTURE_FORMAT), actionName(captureAction));
  drawWrappedCentered(prompt, pageHeight / 2 - 50, pageWidth - 60, 4, UI_12_FONT_ID, EpdFontFamily::BOLD);
  drawWrappedCentered(tr(STR_FLASHCARD_CAPTURE_CANCEL), pageHeight / 2 + 40, pageWidth - 60, 2, SMALL_FONT_ID);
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
