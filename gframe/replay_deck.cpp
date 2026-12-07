#include <algorithm>
#include "replay.h"
#include "deck_manager.h"

namespace ygo {
bool Replay::SaveDeck(size_t index, const wchar_t* filename) {
	if(index >= decks.size())
		return false;
	DeckArray deck = decks[index];
	std::reverse(deck.main.begin(), deck.main.end());
	std::reverse(deck.extra.begin(), deck.extra.end());
	return DeckManager::SaveDeckArray(deck, filename);
}
}
