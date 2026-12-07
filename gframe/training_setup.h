#ifndef YGO_TRAINING_SETUP_H
#define YGO_TRAINING_SETUP_H
#include "../ocgcore/common.h"
#include <algorithm>
#include <vector>
namespace ygo {
// Select actual cards from the loaded database; no effect monsters or alt-art duplicates.
// The selected codes go into TrainingConfig, so undo and saved replays keep the same deck.
template<class CardTable>
std::vector<uint32_t> BuildTrainingOpponentExtra(const CardTable& cards) {
    std::vector<uint32_t> pool, result;
    for(const auto& entry:cards) {
        const auto& card=entry.second;
        if(card.alias || !(card.type&TYPE_MONSTER) || !(card.type&(TYPE_FUSION|TYPE_SYNCHRO|TYPE_XYZ|TYPE_LINK))
            || (card.type&(TYPE_EFFECT|TYPE_TOKEN|TYPE_PENDULUM))) continue;
        pool.push_back(entry.first);
    }
    std::sort(pool.begin(),pool.end());
    for(int copy=0;copy<3 && result.size()<15;++copy)
        for(auto code:pool) {
            result.push_back(code);
            if(result.size()==15) break;
        }
    return result;
}
}
#endif
