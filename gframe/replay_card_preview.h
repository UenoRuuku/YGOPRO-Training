#ifndef YGO_REPLAY_CARD_PREVIEW_H
#define YGO_REPLAY_CARD_PREVIEW_H
#include <cstdint>
namespace ygo {
// UI time only: user inspection temporarily takes priority over replay effects.
class ReplayCardPreview {
public:
    static constexpr uint64_t ManualHoldMs=3000;
    void Reset() { effect_=0;manualUntil_=0;hasPointer_=false; }
    void Effect(uint32_t code) { effect_=code; }
    void ManualInput(uint64_t now) { manualUntil_=now+ManualHoldMs; }
    void PointerMoved(int x,int y,uint64_t now) {
        if(!hasPointer_ || x!=x_ || y!=y_) ManualInput(now);
        hasPointer_=true;x_=x;y_=y;
    }
    uint32_t AutomaticCard(uint64_t now) const { return now>=manualUntil_?effect_:0; }
private:
    uint32_t effect_=0;
    uint64_t manualUntil_=0;
    int x_=0,y_=0;
    bool hasPointer_=false;
};
}
#endif
