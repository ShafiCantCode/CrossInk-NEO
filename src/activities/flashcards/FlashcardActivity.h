#pragma once

#include <EpdFontFamily.h>

#include <map>
#include <string>
#include <vector>

#include "activities/Activity.h"
#include "flashcards/FlashcardControls.h"
#include "flashcards/FlashcardDeck.h"
#include "util/ButtonNavigator.h"

class FlashcardActivity final : public Activity {
  enum class Screen { DeckSelect, CardFront, CardBack, Stats, Error, Settings, Capture };

  struct BrowseEntry {
    flashcards::DirEntry entry;
    flashcards::DeckSummary summary;  // decks only
    uint8_t folderConfidence = 0;     // folders only
  };

  struct ConfidenceTotals {
    uint32_t points = 0;
    uint32_t cards = 0;
  };

  // One card to review: which loaded deck it belongs to and its index in that deck.
  struct StudyItem {
    uint16_t deckIndex = 0;
    uint16_t cardIndex = 0;
  };

  ButtonNavigator buttonNavigator;
  Screen screen = Screen::DeckSelect;
  std::string browseDir = flashcards::kDeckDirectory;
  std::vector<BrowseEntry> entries;
  // Confidence totals per deck, so folder percentages are not recomputed every time the list is rebuilt.
  std::map<std::string, ConfidenceTotals> confidenceCache;
  std::vector<flashcards::Deck> studyDecks;
  std::vector<StudyItem> reviewQueue;
  std::string studyPath;
  bool studyIsFolder = false;
  int skippedDecks = 0;
  int deckIndex = 0;
  int queueIndex = 0;
  int againCount = 0;
  int hardCount = 0;
  int goodCount = 0;
  int easyCount = 0;
  int cardsUntilFullRefresh = 30;
  bool fullRefreshNextRender = false;
  flashcards::Controls controls;
  uint8_t holdMask = 0;  // buttons whose hold already fired; their release must not trigger anything
  int settingsIndex = 0;
  flashcards::Action captureAction = flashcards::Action::Flip;
  unsigned long captureStartedAt = 0;
  std::string notice;
  std::string errorMessage;

  bool atRoot() const { return browseDir == flashcards::kDeckDirectory; }
  // The deck list shows a trailing "settings" row at the top level.
  int rowCount() const { return static_cast<int>(entries.size()) + (atRoot() ? 1 : 0); }
  bool isSettingsRow(int index) const { return atRoot() && index == static_cast<int>(entries.size()); }
  bool isLandscape() const { return flashcards::isLandscapeOrientation(controls.orientation); }
  int hintsHeight() const;

  void applyOrientation();
  void handleStudyInput();
  void performAction(flashcards::Action action);
  void suppressRelease(uint8_t buttonIndex);
  void activateSettingsRow();
  std::string labelForButton(flashcards::Context context, uint8_t buttonIndex) const;
  void drawHints(const char* back, const char* confirm, const char* left, const char* right, const char* up = nullptr,
                 const char* down = nullptr, bool legendIncludesNavigation = true);
  void drawSettings();
  void drawCapture();

  uint8_t folderConfidence(const std::string& folderPath);
  void loadDeckList();
  void startStudy(const std::string& path, bool isFolder);
  void rateCurrentCard(flashcards::Rating rating);
  void markReviewedCardForRefreshCycle();
  void displayWithRefreshPolicy();
  void finishSession();
  bool loadCurrentCard(flashcards::Card& card, std::string* error = nullptr) const;
  void drawDeckSelect();
  void drawStudyCard(bool showingBack);
  void drawStats();
  void drawMessage(const char* title, const std::string& message, const char* confirmLabel = "");
  void drawWrappedCentered(const std::string& text, int y, int maxWidth, int maxLines, int fontId,
                           EpdFontFamily::Style style = EpdFontFamily::REGULAR);

 public:
  explicit FlashcardActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("Flashcards", renderer, mappedInput) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
};
