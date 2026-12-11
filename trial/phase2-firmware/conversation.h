#pragma once
// Short-term chat memory. Cleared after RESET_AFTER_MS of silence, matching Phase 0.

#include <vector>
#include "config.h"

struct Turn {
  String role;     // "user" or "assistant"
  String content;
};

namespace conversation_state {
  std::vector<Turn> turns;
  unsigned long lastTurnAt = 0;
}

// Call before using the history for a new request.
void conversationExpireIfIdle(unsigned long now) {
  if (conversation_state::turns.size() &&
      now - conversation_state::lastTurnAt > RESET_AFTER_MS) {
    conversation_state::turns.clear();
  }
}

const std::vector<Turn>& conversationTurns() { return conversation_state::turns; }

void conversationRecord(const String& userText, const String& reply, unsigned long now) {
  conversation_state::turns.push_back({"user", userText});
  conversation_state::turns.push_back({"assistant", reply});
  while (conversation_state::turns.size() > MAX_HISTORY) {
    conversation_state::turns.erase(conversation_state::turns.begin());
  }
  conversation_state::lastTurnAt = now;
}

void conversationReset() { conversation_state::turns.clear(); }
