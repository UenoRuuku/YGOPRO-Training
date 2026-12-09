#ifndef YGO_REPLAY_CARD_PREVIEW_H
#define YGO_REPLAY_CARD_PREVIEW_H
#include <cstdint>
namespace ygo {
// UI time only: user inspection temporarily takes priority over replay effects.
class ReplayCardPreview {
public:
    static constexpr uint64_t ManualHoldMs=3000;
    void Reset() { effect_=desc_=chain_=0;active_=resolving_=false;manualUntil_=0;hasPointer_=false;++revision_; }
    void Effect(uint32_t code,uint32_t desc=0,int chain=0,bool resolving=false) {
        effect_=code;desc_=desc;chain_=chain;resolving_=resolving;active_=true;++revision_;
    }
    void EndEffect(int chain=0) { if(active_ && (!chain || chain==chain_)) {active_=false;++revision_;} }
    uint32_t EffectCode() const { return effect_; }
    uint32_t Description() const { return desc_; }
    int Chain() const { return chain_; }
    bool Active() const { return active_; }
    bool Resolving() const { return resolving_; }
    uint64_t Revision() const { return revision_; }
    void ManualInput(uint64_t now) { manualUntil_=now+ManualHoldMs; }
    void PointerMoved(int x,int y,uint64_t now) {
        if(!hasPointer_ || x!=x_ || y!=y_) ManualInput(now);
        hasPointer_=true;x_=x;y_=y;
    }
    uint32_t AutomaticCard(uint64_t now) const { return now>=manualUntil_?effect_:0; }
private:
    uint32_t effect_=0,desc_=0;
    int chain_=0;
    bool active_=false,resolving_=false;
    uint64_t revision_=0;
    uint64_t manualUntil_=0;
    int x_=0,y_=0;
    bool hasPointer_=false;
};
}
#endif
