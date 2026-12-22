#pragma once

#include <EpdFontFamily.h>

#include <string>
#include <vector>

#include "activities/Activity.h"
#include "flashcards/FlashcardDeck.h"
#include "util/ButtonNavigator.h"

class FlashcardActivity final : public Activity {
  enum class Screen { DeckSelect, CardFront, CardBack, Stats, Error };

  struct BrowseEntry {
    flashcards::DirEntry entry;
    flashcards::DeckSummary summary;  // decks only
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
  bool easyLongPressFired = false;
  std::string errorMessage;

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
  void loop() override;
  void render(RenderLock&&) override;
};
