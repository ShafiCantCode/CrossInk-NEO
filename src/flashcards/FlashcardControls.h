#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// Per-user flashcard controls: which button (short press or hold) triggers each study action, and the screen
// orientation used while studying. Stored separately from the global settings so flashcards stay self-contained.
namespace flashcards {

constexpr const char* kControlsPath = "/.crosspoint/flashcards/controls.bin";

enum class Action : uint8_t { Flip = 0, Again, Hard, Good, Easy, Back, Count };
constexpr int kActionCount = static_cast<int>(Action::Count);
constexpr int kSlotsPerAction = 2;

// Bindable buttons follow MappedInputManager's logical order: Back, Confirm, Left, Right, Up, Down.
constexpr uint8_t kBindableButtons = 6;
constexpr uint8_t kNoButton = 0xFF;

// Orientation values: 0 portrait, 1 landscape clockwise, 2 portrait inverted, 3 landscape counter-clockwise.
constexpr uint8_t kOrientationCount = 4;

// The card-front screen accepts Flip and Back; the answer screen accepts the ratings and Back.
enum class Context : uint8_t { Front, Answer };

struct Binding {
  uint8_t button = kNoButton;
  bool hold = false;

  bool isSet() const { return button != kNoButton; }
  bool operator==(const Binding& other) const { return button == other.button && hold == other.hold; }
};

struct Controls {
  Binding slots[kActionCount][kSlotsPerAction];
  uint8_t orientation = 0;
  bool decayEnabled = true;  // confidence fades with time since the last review
};

enum class BindResult : uint8_t {
  Ok,
  Invalid,
  // Taking the button would leave an essential action (Flip, Good or Back) with no button.
  WouldUnbindEssential,
};

Controls defaultControls();
bool isLandscapeOrientation(uint8_t orientation);
bool actionAppliesIn(Action action, Context context);
bool isEssentialAction(Action action);

// Makes `binding` the only binding of `action`. The same button and press type is taken away from other actions
// that are active on the same screen. When that would strand an essential action, nothing changes and
// `blocked` (if given) names the action.
BindResult bindAction(Controls& controls, Action action, Binding binding, Action* blocked = nullptr);

bool hasBinding(const Controls& controls, Context context, uint8_t button, bool hold);
bool resolveAction(const Controls& controls, Context context, uint8_t button, bool hold, Action& action);

std::string serializeControls(const Controls& controls);
// Returns false (leaving `out` as defaults) when the data is missing, truncated or from an unknown version.
bool parseControls(const uint8_t* data, size_t length, Controls& out);

bool loadControls(Controls& out);
bool saveControls(const Controls& controls);
// Loads the saved controls and applies their confidence-decay choice. For code that shows confidence without
// going through the flashcard screens (the web page).
void applySavedDecayPreference();

}  // namespace flashcards
