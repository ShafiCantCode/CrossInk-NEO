#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace flashcards {

constexpr const char* kDeckDirectory = "/flashcards";
constexpr const char* kProgressDirectory = "/.crosspoint/flashcards/progress";
constexpr int kMaxFolderDepth = 4;
constexpr size_t kMaxFolderDecks = 16;
constexpr size_t kMaxDeckFileBytes = 512U * 1024U;
constexpr size_t kMaxLoadedCards = 300;
constexpr size_t kMaxFrontBytes = 512;
constexpr size_t kMaxBackBytes = 1024;
constexpr uint32_t kHeapReserveBytes = 24U * 1024U;
constexpr uint32_t kMinLargestHeapBlockBytes = 8U * 1024U;

enum class Rating : uint8_t { Again = 1, Hard = 2, Good = 3, Easy = 4 };

struct Card {
  std::string front;
  std::string back;
  uint32_t hash = 0;
};

struct CardRef {
  uint32_t offset = 0;
  uint16_t lineBytes = 0;
  uint32_t hash = 0;
};

struct ProgressRecord {
  uint32_t cardHash = 0;
  uint16_t reviewCount = 0;
  uint16_t lapseCount = 0;
  uint16_t intervalSessions = 0;
  uint16_t easePermille = 2500;
  uint16_t dueSession = 0;
  uint16_t lastReviewedSession = 0;
  uint16_t againCount = 0;
  uint16_t hardCount = 0;
  uint16_t goodCount = 0;
  uint16_t easyCount = 0;
  uint8_t lastRating = 0;
  uint16_t lastReviewedDay = 0;  // days since 1970 (0 = unknown, e.g. the clock was not set)
};

struct Deck {
  std::string path;
  std::string title;
  std::vector<Card> cards;
  std::vector<CardRef> cardRefs;
  std::vector<ProgressRecord> progress;
  uint32_t deckHash = 0;
  uint32_t totalReviews = 0;
  uint32_t totalAgain = 0;
  uint32_t totalHard = 0;
  uint32_t totalGood = 0;
  uint32_t totalEasy = 0;
  uint32_t totalLapses = 0;
  uint16_t sessionCount = 0;
  uint16_t totalSessions = 0;
  uint16_t lastStudiedSession = 0;
};

struct DeckSummary {
  std::string path;
  std::string title;
  uint16_t totalCards = 0;
  uint16_t newCards = 0;
  uint16_t dueCards = 0;
  uint16_t reviewedCards = 0;
  uint16_t learningCards = 0;
  uint16_t matureCards = 0;
  uint32_t totalReviews = 0;
  uint32_t totalAgain = 0;
  uint32_t totalHard = 0;
  uint32_t totalGood = 0;
  uint32_t totalEasy = 0;
  uint32_t totalLapses = 0;
  uint16_t sessionCount = 0;
  uint16_t totalSessions = 0;
  uint16_t lastStudiedSession = 0;
  uint16_t retentionPermille = 0;
  // Sum of every card's confidence score (0-100, new cards score 0) and the resulting deck percentage.
  uint32_t confidencePoints = 0;
  uint8_t confidencePercent = 0;
  bool valid = false;
  std::string error;
};

// Today as days since 1970, or 0 when the device does not have a trustworthy clock.
uint16_t currentDay();
// When enabled, confidence fades with the days since a card was last reviewed.
void setConfidenceDecayEnabled(bool enabled);
bool confidenceDecayEnabled();

// How well a card is known, 0-100, judged from its review history: new cards score 0, a card whose last answer was
// "Again" scores low, and the score climbs as the review interval grows. With decay enabled it then fades the longer
// the card has gone without a review.
uint8_t cardConfidence(const ProgressRecord& record);
// Same as cardConfidence but with the date and decay choice given explicitly.
uint8_t cardConfidenceAt(const ProgressRecord& record, uint16_t today, bool decay);
// Rounded percentage for `points` out of `cards` cards (each worth up to 100 points).
uint8_t confidencePercent(uint32_t points, uint32_t cards);

// One row of the deck browser: either a sub-folder or a deck file.
struct DirEntry {
  std::string path;
  std::string name;
  bool isFolder = false;
  uint16_t deckCount = 0;  // folders only: decks inside, including nested folders
};

void ensureDirectories();
// Every deck under the deck directory, including decks inside sub-folders.
std::vector<std::string> scanDeckFiles();
// Deck files inside `dir`, optionally including nested folders.
std::vector<std::string> scanDeckFilesIn(const std::string& dir, bool recursive);
// Sub-folders first, then deck files, each group sorted by name.
std::vector<DirEntry> scanDirectory(const std::string& dir);
std::string parentDirectory(const std::string& dir);
std::string folderDisplayName(const std::string& dir);
// True for a path under the deck directory that contains no relative segments.
bool isPathInDeckDirectory(const std::string& path);
std::string deckDisplayName(const std::string& path);
std::string progressPathForDeck(const std::string& path);
bool loadDeck(const std::string& path, Deck& deck, std::string* error = nullptr);
bool loadCard(const Deck& deck, size_t index, Card& card, std::string* error = nullptr);
bool loadProgress(Deck& deck, std::string* error = nullptr);
bool saveProgress(const Deck& deck);
DeckSummary summarizeDeck(const std::string& path);
std::vector<int> buildReviewQueue(const Deck& deck);
ProgressRecord* findProgress(Deck& deck, uint32_t cardHash);
const ProgressRecord* findProgress(const Deck& deck, uint32_t cardHash);
ProgressRecord& findOrCreateProgress(Deck& deck, uint32_t cardHash);
void startSession(Deck& deck);
void applyRating(Deck& deck, const Card& card, Rating rating);

}  // namespace flashcards
