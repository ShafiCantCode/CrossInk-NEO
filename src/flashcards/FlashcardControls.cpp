#include "FlashcardControls.h"

#include <HalStorage.h>
#include <Logging.h>

#include <cstring>

#include "FlashcardDeck.h"

namespace flashcards {
namespace {

constexpr char TAG[] = "FCCTL";
constexpr uint8_t kMagic0 = 'F';
constexpr uint8_t kMagic1 = 'C';
constexpr uint8_t kMagic2 = 'C';
constexpr uint8_t kVersion = 1;
constexpr size_t kHeaderBytes = 8;
constexpr size_t kBodyBytes = static_cast<size_t>(kActionCount) * kSlotsPerAction * 2;

bool sharesContext(const Action a, const Action b) {
  return (actionAppliesIn(a, Context::Front) && actionAppliesIn(b, Context::Front)) ||
         (actionAppliesIn(a, Context::Answer) && actionAppliesIn(b, Context::Answer));
}

bool anyBindingLeft(const Controls& controls, const int actionIndex, const Binding& removed) {
  for (const Binding& slot : controls.slots[actionIndex]) {
    if (slot.isSet() && !(slot == removed)) return true;
  }
  return false;
}

void clearAction(Controls& controls, const Action action) {
  for (Binding& slot : controls.slots[static_cast<int>(action)]) slot = Binding{};
}

void setSingle(Controls& controls, const Action action, const Binding binding) {
  clearAction(controls, action);
  controls.slots[static_cast<int>(action)][0] = binding;
}

void setPair(Controls& controls, const Action action, const Binding first, const Binding second) {
  clearAction(controls, action);
  controls.slots[static_cast<int>(action)][0] = first;
  controls.slots[static_cast<int>(action)][1] = second;
}

// Logical button indexes, matching MappedInputManager::Button.
constexpr uint8_t kBack = 0;
constexpr uint8_t kConfirm = 1;
constexpr uint8_t kLeft = 2;
constexpr uint8_t kRight = 3;
constexpr uint8_t kUp = 4;
constexpr uint8_t kDown = 5;

}  // namespace

Controls defaultControls() {
  Controls controls;
  controls.orientation = 0;
  setSingle(controls, Action::Flip, Binding{kConfirm, false});
  setPair(controls, Action::Again, Binding{kLeft, false}, Binding{kUp, false});
  setPair(controls, Action::Hard, Binding{kRight, false}, Binding{kDown, false});
  setSingle(controls, Action::Good, Binding{kConfirm, false});
  setSingle(controls, Action::Easy, Binding{kConfirm, true});
  setSingle(controls, Action::Back, Binding{kBack, false});
  return controls;
}

bool isLandscapeOrientation(const uint8_t orientation) { return orientation == 1 || orientation == 3; }

bool actionAppliesIn(const Action action, const Context context) {
  switch (action) {
    case Action::Flip:
      return context == Context::Front;
    case Action::Again:
    case Action::Hard:
    case Action::Good:
    case Action::Easy:
      return context == Context::Answer;
    case Action::Back:
      return true;
    case Action::Count:
      break;
  }
  return false;
}

bool isEssentialAction(const Action action) {
  return action == Action::Flip || action == Action::Good || action == Action::Back;
}

BindResult bindAction(Controls& controls, const Action action, const Binding binding, Action* blocked) {
  if (static_cast<int>(action) >= kActionCount || !binding.isSet() || binding.button >= kBindableButtons) {
    return BindResult::Invalid;
  }

  // First check that no essential action would be left without a button.
  for (int other = 0; other < kActionCount; ++other) {
    if (other == static_cast<int>(action)) continue;
    const Action otherAction = static_cast<Action>(other);
    if (!sharesContext(action, otherAction) || !isEssentialAction(otherAction)) continue;
    bool holdsBinding = false;
    for (const Binding& slot : controls.slots[other]) {
      if (slot == binding) holdsBinding = true;
    }
    if (holdsBinding && !anyBindingLeft(controls, other, binding)) {
      if (blocked != nullptr) *blocked = otherAction;
      return BindResult::WouldUnbindEssential;
    }
  }

  for (int other = 0; other < kActionCount; ++other) {
    if (other == static_cast<int>(action)) continue;
    if (!sharesContext(action, static_cast<Action>(other))) continue;
    for (Binding& slot : controls.slots[other]) {
      if (slot == binding) slot = Binding{};
    }
    // Keep a single remaining binding in the first slot.
    if (!controls.slots[other][0].isSet() && controls.slots[other][1].isSet()) {
      controls.slots[other][0] = controls.slots[other][1];
      controls.slots[other][1] = Binding{};
    }
  }

  setSingle(controls, action, binding);
  return BindResult::Ok;
}

bool hasBinding(const Controls& controls, const Context context, const uint8_t button, const bool hold) {
  Action ignored;
  return resolveAction(controls, context, button, hold, ignored);
}

bool resolveAction(const Controls& controls, const Context context, const uint8_t button, const bool hold,
                   Action& action) {
  const Binding wanted{button, hold};
  for (int index = 0; index < kActionCount; ++index) {
    const Action candidate = static_cast<Action>(index);
    if (!actionAppliesIn(candidate, context)) continue;
    for (const Binding& slot : controls.slots[index]) {
      if (slot.isSet() && slot == wanted) {
        action = candidate;
        return true;
      }
    }
  }
  return false;
}

std::string serializeControls(const Controls& controls) {
  std::string out;
  out.reserve(kHeaderBytes + kBodyBytes);
  out.push_back(static_cast<char>(kMagic0));
  out.push_back(static_cast<char>(kMagic1));
  out.push_back(static_cast<char>(kMagic2));
  out.push_back(static_cast<char>(kVersion));
  out.push_back(static_cast<char>(controls.orientation));
  out.push_back(static_cast<char>(kSlotsPerAction));
  out.push_back(static_cast<char>(kActionCount));
  out.push_back(static_cast<char>(controls.decayEnabled ? 0 : 1));  // bit 0 set = decay switched off
  for (int action = 0; action < kActionCount; ++action) {
    for (const Binding& slot : controls.slots[action]) {
      out.push_back(static_cast<char>(slot.button));
      out.push_back(static_cast<char>(slot.hold ? 1 : 0));
    }
  }
  return out;
}

bool parseControls(const uint8_t* data, const size_t length, Controls& out) {
  out = defaultControls();
  if (data == nullptr || length != kHeaderBytes + kBodyBytes) return false;
  if (data[0] != kMagic0 || data[1] != kMagic1 || data[2] != kMagic2 || data[3] != kVersion) return false;
  if (data[5] != kSlotsPerAction || data[6] != kActionCount) return false;

  Controls parsed;
  parsed.orientation = data[4] < kOrientationCount ? data[4] : 0;
  parsed.decayEnabled = (data[7] & 1) == 0;
  size_t offset = kHeaderBytes;
  for (int action = 0; action < kActionCount; ++action) {
    for (Binding& slot : parsed.slots[action]) {
      const uint8_t button = data[offset];
      const uint8_t hold = data[offset + 1];
      offset += 2;
      if (button != kNoButton && (button >= kBindableButtons || hold > 1)) return false;
      slot.button = button;
      slot.hold = button != kNoButton && hold == 1;
    }
  }

  // Never accept a file that leaves the study screens without a way to flip, answer or leave.
  for (int index = 0; index < kActionCount; ++index) {
    const Action action = static_cast<Action>(index);
    if (!isEssentialAction(action)) continue;
    if (!parsed.slots[index][0].isSet() && !parsed.slots[index][1].isSet()) return false;
  }
  out = parsed;
  return true;
}

bool loadControls(Controls& out) {
  out = defaultControls();
  HalFile file;
  if (!Storage.openFileForRead(TAG, std::string(kControlsPath), file)) return false;
  uint8_t buffer[kHeaderBytes + kBodyBytes + 1] = {};
  const int read = file.read(buffer, sizeof(buffer));
  file.close();
  if (read <= 0) return false;
  return parseControls(buffer, static_cast<size_t>(read), out);
}

void applySavedDecayPreference() {
  Controls controls;
  loadControls(controls);
  setConfidenceDecayEnabled(controls.decayEnabled);
}

bool saveControls(const Controls& controls) {
  ensureDirectories();
  HalFile file;
  if (!Storage.openFileForWrite(TAG, std::string(kControlsPath), file)) {
    LOG_ERR(TAG, "failed to save controls");
    return false;
  }
  const std::string bytes = serializeControls(controls);
  const size_t written = file.write(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
  file.close();
  return written == bytes.size();
}

}  // namespace flashcards
